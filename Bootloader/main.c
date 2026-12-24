#include "stm32f7xx.h"

#include "boot_flash.h"
#include "boot_platform.h"
#include "boot_receiver.h"
#include "boot_update.h"

#define HSI_HZ    16000000U
#define UART_BAUD 115200U

/* Pinos que comandam saidas. PA13/PA14 (SWD) ficam de fora. */
#define OUTPUT_PINS_A ((1U << 8) | (1U << 9) | (1U << 10) | (1U << 15))
#define OUTPUT_PINS_B 0xFF80U /* PB7..PB15 */
#define OUTPUT_PINS_C 0x1FC0U /* PC6..PC12 */

/* Entrada com pull-down: nivel baixo desliga as saidas de potencia. */
static void HoldPinsLow(GPIO_TypeDef *port, uint32_t pins)
{
    uint32_t mask = 0U;
    uint32_t pull_down = 0U;
    for (uint32_t pin = 0U; pin < 16U; ++pin)
    {
        if ((pins & (1U << pin)) != 0U)
        {
            mask |= 3U << (2U * pin);
            pull_down |= 2U << (2U * pin);
        }
    }
    port->PUPDR = (port->PUPDR & ~mask) | pull_down;
    port->MODER &= ~mask;
}

static void Outputs_HoldOff(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN | RCC_AHB1ENR_GPIOCEN;
    (void)RCC->AHB1ENR;
    HoldPinsLow(GPIOA, OUTPUT_PINS_A);
    HoldPinsLow(GPIOB, OUTPUT_PINS_B);
    HoldPinsLow(GPIOC, OUTPUT_PINS_C);
}

static void UART_Init(void)
{
    /* Apos o reset a CPU ja roda no HSI de 16 MHz. */
    RCC->DCKCFGR2 = (RCC->DCKCFGR2 & ~RCC_DCKCFGR2_UART4SEL) | RCC_DCKCFGR2_UART4SEL_1;
    RCC->APB1ENR |= RCC_APB1ENR_UART4EN;
    (void)RCC->APB1ENR;

    UART4->BRR = (HSI_HZ + UART_BAUD / 2U) / UART_BAUD;
    UART4->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE;

    /* PA0 TX e PA1 RX em AF8. Pull-up no RX para nao flutuar sem cabo. */
    GPIOA->PUPDR = (GPIOA->PUPDR & ~0xFU) | (1U << 2);
    GPIOA->AFR[0] = (GPIOA->AFR[0] & ~0xFFU) | 0x88U;
    GPIOA->MODER = (GPIOA->MODER & ~0xFU) | 0xAU;

    /* Tick de 1 ms por consulta, sem interrupcao. */
    SysTick->LOAD = HSI_HZ / 1000U - 1U;
    SysTick->VAL = 0U;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;
}

static void UART_Write(const uint8_t *data, size_t length)
{
    for (size_t i = 0U; i < length; ++i)
    {
        while ((UART4->ISR & USART_ISR_TXE) == 0U) {}
        UART4->TDR = data[i];
    }
}

static size_t HandleReset(const Boot_FrameView *request, uint8_t *response,
                          size_t capacity, bool *reset_after_ack)
{
    uint8_t payload[2] = {BOOT_INVALID_ARGUMENT, 0xFFU};
    if (request->payload_length == 1U)
    {
        payload[1] = request->payload[0];
        if (payload[1] <= 1U)
        {
            *reset_after_ack = BootPlatform_PrepareReset(payload[1]);
            payload[0] = *reset_after_ack ? BOOT_OK : BOOT_FLASH_ERROR;
        }
    }
    return BootProtocol_BuildFrame(BOOT_CMD_RESET | BOOT_PROTOCOL_RESPONSE_FLAG,
                                   request->sequence, payload, sizeof(payload),
                                   response, capacity);
}

int main(void)
{
    uint32_t now_ms = 0U;
    Boot_Receiver receiver;
    Boot_FrameView request;
    Boot_Update update = {0};
    uint8_t response[BOOT_PROTOCOL_MIN_FRAME_SIZE + 29U];

    Outputs_HoldOff();
    BootFlash_Init();
    Boot_AppVectors vectors;
    bool stay = BootPlatform_ConsumeRequest();
    stay = !BootUpdate_ValidateInstalled(&vectors) || stay;
    BootReceiver_Init(&receiver);
    UART_Init();

    for (;;)
    {
        if ((SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) != 0U)
        {
            ++now_ms;
        }
        if (!stay && now_ms >= BOOT_WINDOW_MS)
        {
            BootPlatform_Jump(vectors);
        }

        uint32_t status = UART4->ISR;
        if ((status & (USART_ISR_ORE | USART_ISR_FE | USART_ISR_NE | USART_ISR_PE)) != 0U)
        {
            UART4->ICR = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NCF | USART_ICR_PECF;
            if ((status & USART_ISR_RXNE) != 0U)
            {
                (void)UART4->RDR;
            }
            BootReceiver_Init(&receiver);
        }
        else if ((status & USART_ISR_RXNE) != 0U)
        {
            uint8_t byte = (uint8_t)UART4->RDR;
            if (BootReceiver_PushByteTimed(&receiver, byte, now_ms, &request) == BOOT_RX_FRAME_READY)
            {
                size_t length = BootProtocol_BuildInfoResponse(&request, response, sizeof(response));
                bool reset_after_ack = false;
                if (request.command == BOOT_CMD_RESET)
                {
                    length = HandleReset(&request, response, sizeof(response), &reset_after_ack);
                }
                else if (length == 0U)
                {
                    length = BootUpdate_Respond(&update, &request, response, sizeof(response));
                }
                /* Qualquer comando valido segura o bootloader ate o proximo reset. */
                stay = stay || length != 0U;
                UART_Write(response, length);
                if (reset_after_ack)
                {
                    while ((UART4->ISR & USART_ISR_TC) == 0U) {}
                    NVIC_SystemReset();
                }
            }
        }
    }
}
