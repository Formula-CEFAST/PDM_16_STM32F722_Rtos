/*
 * boot_service.c
 *
 * Unico comando aceito: RESET com modo 1 (ir para o bootloader).
 * E recusado enquanto alguma saida controlada estiver ligada ou comandada.
 * As saidas AlwaysOn nao contam.
 */

#include "boot_service.h"
#include "main.h"
#include "cmsis_os.h"
#include "FreeRTOS.h"
#include "task.h"
#include "app_data.h"
#include "driver_cfg.h"
#include "BootProtocol/boot_config.h"
#include "BootProtocol/boot_receiver.h"

#define STATUS_OK               0u
#define STATUS_INVALID_ARGUMENT 2u
#define STATUS_FLASH_ERROR      4u
#define STATUS_OUTPUT_ACTIVE    9u
#define RX_RING_SIZE            128u   /* potencia de 2 */

static volatile uint8_t  rxRing[RX_RING_SIZE];
static volatile uint32_t rxHead;       /* escrito so pela interrupcao */
static uint32_t rxTail;                /* escrito so pela tarefa */
static TaskHandle_t bootTask;
static Boot_Receiver receiver;

/* A interrupcao da UART4 nao esta habilitada no CubeMX: este e o unico handler. */
void UART4_IRQHandler(void)
{
    BaseType_t woken = pdFALSE;
    const uint32_t status = UART4->ISR;

    if ((status & (USART_ISR_ORE | USART_ISR_FE | USART_ISR_NE | USART_ISR_PE)) != 0u)
    {
        /* O byte ruim entra no quadro e o CRC o rejeita. */
        UART4->ICR = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NCF | USART_ICR_PECF;
    }
    if ((status & USART_ISR_RXNE) != 0u)
    {
        rxRing[rxHead % RX_RING_SIZE] = (uint8_t)UART4->RDR;
        rxHead++;
        vTaskNotifyGiveFromISR(bootTask, &woken);
    }
    portYIELD_FROM_ISR(woken);
}

/* Olha o comando recebido e tambem o que os timers e pinos estao fazendo. */
static bool AnyOutputActive(void)
{
    for (uint8_t i = 0u; i < 8u; ++i)
    {
        if (canOutStatus[i] != 0u || genericPWMDuty[i] != 0u)
            return true;
    }
    for (uint8_t i = 0u; i < MAX_INDICE_DRIVERS; ++i)
    {
        const driver_CfgType *drv = &driver_CfgParam[i];
        if (drv->self_check_running)
            return true;
        if (drv->output_enable && drv->TIM_Handle != NULL &&
            __HAL_TIM_GET_COMPARE(drv->TIM_Handle, drv->TIM_Channel) != 0u)
            return true;
    }
    return (BUCK_2_GPIO_Port->ODR & BUCK_2_Pin) != 0u ||
           (Alternator_Relay_GPIO_Port->ODR & Alternator_Relay_Pin) != 0u;
}

/* O bootloader le esta marca (RTC BKP0R/BKP1R) depois do reset e a apaga. */
static bool RequestBootloader(void)
{
    __HAL_RCC_PWR_CLK_ENABLE();
    SET_BIT(RCC->APB1ENR, RCC_APB1ENR_RTCEN);
    HAL_PWR_EnableBkUpAccess();
    RTC->BKP0R = BOOT_REQUEST_MARKER;
    RTC->BKP1R = ~BOOT_REQUEST_MARKER;
    const bool ok = RTC->BKP0R == BOOT_REQUEST_MARKER && RTC->BKP1R == ~BOOT_REQUEST_MARKER;
    HAL_PWR_DisableBkUpAccess();
    return ok;
}

static void SendResponse(const Boot_FrameView *request, uint8_t status, uint8_t mode)
{
    const uint8_t payload[2] = {status, mode};
    uint8_t frame[BOOT_PROTOCOL_MIN_FRAME_SIZE + sizeof(payload)];
    const size_t length = BootProtocol_BuildFrame(BOOT_CMD_RESET | BOOT_PROTOCOL_RESPONSE_FLAG,
                                                  request->sequence, payload, sizeof(payload),
                                                  frame, sizeof(frame));
    for (size_t i = 0u; i < length; ++i)
    {
        while ((UART4->ISR & USART_ISR_TXE) == 0u) { }
        UART4->TDR = frame[i];
    }
    while ((UART4->ISR & USART_ISR_TC) == 0u) { }
}

static void HandleRequest(const Boot_FrameView *request)
{
    if (request->command != BOOT_CMD_RESET)
        return;

    const uint8_t mode = (request->payload_length == 1u) ? request->payload[0] : 0xFFu;
    if (mode != 1u)
    {
        SendResponse(request, STATUS_INVALID_ARGUMENT, mode);
        return;
    }

    /* Com as tarefas paradas, nenhuma saida liga entre a checagem e o reset. */
    vTaskSuspendAll();
    uint8_t status = STATUS_OUTPUT_ACTIVE;
    if (!AnyOutputActive())
        status = RequestBootloader() ? STATUS_OK : STATUS_FLASH_ERROR;
    SendResponse(request, status, mode);
    if (status == STATUS_OK)
        NVIC_SystemReset();
    (void)xTaskResumeAll();
}

static void BootServiceTask(void *argument)
{
    (void)argument;
    Boot_FrameView request;

    BootReceiver_Init(&receiver);
    /* Pull-up no RX: sem cabo, o pino flutuante geraria interrupcoes. */
    MODIFY_REG(GPIOA->PUPDR, GPIO_PUPDR_PUPDR1, GPIO_PUPDR_PUPDR1_0);
    HAL_NVIC_SetPriority(UART4_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(UART4_IRQn);
    SET_BIT(UART4->CR1, USART_CR1_RXNEIE);

    for (;;)
    {
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (rxHead - rxTail > RX_RING_SIZE)
            rxTail = rxHead;           /* fila estourou: descarta tudo */
        while (rxTail != rxHead)
        {
            const uint8_t byte = rxRing[rxTail % RX_RING_SIZE];
            rxTail++;
            if (BootReceiver_PushByteTimed(&receiver, byte, HAL_GetTick(), &request)
                == BOOT_RX_FRAME_READY)
                HandleRequest(&request);
        }
    }
}

void BootService_Init(void)
{
    static const osThreadAttr_t attributes = {
        .name = "bootService",
        .stack_size = 256 * 4,
        .priority = (osPriority_t) osPriorityLow,
    };
    bootTask = (TaskHandle_t)osThreadNew(BootServiceTask, NULL, &attributes);
    if (bootTask == NULL)
        Error_Handler();
}
