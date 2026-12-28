/*
 * uart_link.c
 *
 * UART4 (PA0/PA1), 115200 8N1, com o mesmo quadro do bootloader.
 * Uma tarefa de prioridade baixa trata os pedidos e a telemetria.
 *
 * A recepcao usa DMA: a interrupcao do ADC1 demora mais que um byte (87 us), e recebendo
 * byte a byte por interrupcao a PDM perdia cerca de 0,6% deles.
 */

#include "uart_link.h"
#include "boot_service.h"
#include "telemetry.h"
#include "output_test.h"
#include "can_list.h"
#include "config_link.h"
#include "protection_link.h"
#include "version_link.h"
#include "heartbeat_link.h"
#include "current_sim.h"
#include "can_test.h"
#include "main.h"
#include "cmsis_os.h"
#include "FreeRTOS.h"
#include "task.h"
#include "BootProtocol/boot_config.h"
#include "BootProtocol/boot_receiver.h"

#define RX_RING_SIZE  512u             /* o maior quadro chega inteiro antes de a tarefa acordar */
#define TX_FRAME_SIZE (BOOT_PROTOCOL_MIN_FRAME_SIZE + BOOT_PROTOCOL_MAX_PAYLOAD)

static volatile uint8_t rxRing[RX_RING_SIZE];   /* escrito pelo DMA, em circulo */
static uint32_t rxTail;                         /* proxima posicao a ler */
static uint8_t  txFrame[TX_FRAME_SIZE];
static uint16_t txLength;
static uint16_t txPosition;            /* durante o envio, so a interrupcao mexe */
static volatile bool txBusy;
static TaskHandle_t linkTask;
static Boot_Receiver receiver;

/* A interrupcao da UART4 nao esta habilitada no CubeMX: este e o unico handler. */
void UART4_IRQHandler(void)
{
    BaseType_t woken = pdFALSE;
    const uint32_t status = UART4->ISR;

    /* Um byte com erro entra no quadro e o CRC o rejeita. */
    if ((status & (USART_ISR_IDLE | USART_ISR_ORE | USART_ISR_FE | USART_ISR_NE | USART_ISR_PE)) != 0u)
        UART4->ICR = USART_ICR_IDLECF | USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NCF | USART_ICR_PECF;
    if ((status & USART_ISR_IDLE) != 0u)
        vTaskNotifyGiveFromISR(linkTask, &woken);   /* o PC parou de enviar: ha pedido para ler */
    if (txBusy && (status & USART_ISR_TXE) != 0u)
    {
        UART4->TDR = txFrame[txPosition++];
        if (txPosition == txLength)
        {
            CLEAR_BIT(UART4->CR1, USART_CR1_TXEIE);
            txBusy = false;
        }
    }
    portYIELD_FROM_ISR(woken);
}

bool UartLink_IsBusy(void)
{
    return txBusy;
}

bool UartLink_Send(uint8_t command, uint16_t sequence, const uint8_t *payload, uint16_t length)
{
    if (txBusy)
        return false;

    txLength = (uint16_t)BootProtocol_BuildFrame(command, sequence, payload, length,
                                                 txFrame, sizeof(txFrame));
    if (txLength == 0u)
        return false;

    txPosition = 0u;
    txBusy = true;
    SET_BIT(UART4->CR1, USART_CR1_TXEIE);
    return true;
}

void UartLink_SetUrgent(bool urgent)
{
    const UBaseType_t priority = urgent ? (UBaseType_t)osPriorityHigh7 : (UBaseType_t)osPriorityLow;

    if (uxTaskPriorityGet(linkTask) != priority)
        vTaskPrioritySet(linkTask, priority);
}

void UartLink_WaitSent(void)
{
    while (txBusy) { }
    while ((UART4->ISR & USART_ISR_TC) == 0u) { }
}

/* DMA1 Stream2 canal 4 = UART4_RX. Nao aparece no CubeMX. */
static void StartReception(void)
{
    __HAL_RCC_DMA1_CLK_ENABLE();
    DMA1_Stream2->CR = 0u;
    while ((DMA1_Stream2->CR & DMA_SxCR_EN) != 0u) { }
    DMA1->LIFCR = DMA_LIFCR_CTCIF2 | DMA_LIFCR_CHTIF2 | DMA_LIFCR_CTEIF2 |
                  DMA_LIFCR_CDMEIF2 | DMA_LIFCR_CFEIF2;
    DMA1_Stream2->PAR  = (uint32_t)&UART4->RDR;
    DMA1_Stream2->M0AR = (uint32_t)rxRing;
    DMA1_Stream2->NDTR = RX_RING_SIZE;
    DMA1_Stream2->FCR  = 0u;
    DMA1_Stream2->CR   = DMA_CHANNEL_4 | DMA_SxCR_MINC | DMA_SxCR_CIRC;
    SET_BIT(DMA1_Stream2->CR, DMA_SxCR_EN);

    /* Pull-up no RX: sem cabo, o pino flutuante geraria interrupcoes. */
    MODIFY_REG(GPIOA->PUPDR, GPIO_PUPDR_PUPDR1, GPIO_PUPDR_PUPDR1_0);
    SET_BIT(UART4->CR3, USART_CR3_DMAR);
    HAL_NVIC_SetPriority(UART4_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(UART4_IRQn);
    SET_BIT(UART4->CR1, USART_CR1_IDLEIE);
}

static void LinkTask(void *argument)
{
    (void)argument;
    Boot_FrameView request;

    BootReceiver_Init(&receiver);
    StartReception();

    for (;;)
    {
        /* Sem painel pedindo telemetria, dorme ate chegar um pedido. */
        (void)ulTaskNotifyTake(pdTRUE, Telemetry_Service());
        while (rxTail != (RX_RING_SIZE - DMA1_Stream2->NDTR) % RX_RING_SIZE)
        {
            const uint8_t byte = rxRing[rxTail];
            rxTail = (rxTail + 1u) % RX_RING_SIZE;
            if (BootReceiver_PushByteTimed(&receiver, byte, HAL_GetTick(), &request)
                != BOOT_RX_FRAME_READY)
                continue;
            if (request.command == TELEMETRY_COMMAND)
                Telemetry_OnRequest();
            else if (request.command == OUTPUT_TEST_COMMAND)
                OutputTest_OnRequest(&request);
            else if (request.command == CAN_LIST_COMMAND)
                CanList_OnRequest(&request);
            else if (request.command == CONFIG_READ_COMMAND)
                ConfigLink_OnRead(&request);
            else if (request.command == CONFIG_WRITE_COMMAND)
                ConfigLink_OnWrite(&request);
            else if (request.command == CONFIG_SAVE_COMMAND)
                ConfigLink_OnSave(&request);
            else if (request.command == PROTECTION_COMMAND)
                ProtectionLink_OnRequest(&request);
            else if (request.command == VERSION_COMMAND)
                VersionLink_OnRequest(&request);
            else if (request.command == HEARTBEAT_COMMAND)
                HeartbeatLink_OnRequest(&request);
#ifdef PDM_CORRENTE_SIMULADA
            else if (request.command == CURRENT_SIM_COMMAND)
                CurrentSim_OnRequest(&request);
#endif
#ifdef PDM_CAN_LOOPBACK
            else if (request.command == CAN_TEST_COMMAND)
                CanTest_OnRequest(&request);
#endif
            else if (request.command == BOOT_CMD_RESET)
                BootService_OnResetRequest(&request);
        }
    }
}

void UartLink_Init(void)
{
    static const osThreadAttr_t attributes = {
        .name = "uartLink",
        .stack_size = 256 * 4,
        .priority = (osPriority_t) osPriorityLow,
    };
    linkTask = (TaskHandle_t)osThreadNew(LinkTask, NULL, &attributes);
    if (linkTask == NULL)
        Error_Handler();
}
