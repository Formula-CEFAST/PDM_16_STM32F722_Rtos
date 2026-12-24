#include "boot_platform.h"
#include "boot_config.h"
#include "stm32f7xx.h"

static bool BackupWriteAccess(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_PWREN | RCC_APB1ENR_RTCEN;
    (void)RCC->APB1ENR;
    PWR->CR1 |= PWR_CR1_DBP;
    for (uint32_t i = 0U; i < 1000U; ++i)
    {
        if ((PWR->CR1 & PWR_CR1_DBP) != 0U)
        {
            return true;
        }
    }
    return false;
}

bool BootPlatform_ConsumeRequest(void)
{
    bool software_reset = (RCC->CSR & RCC_CSR_SFTRSTF) != 0U;
    RCC->CSR |= RCC_CSR_RMVF;
    if (!BackupWriteAccess())
    {
        return false;
    }
    bool requested = software_reset && RTC->BKP0R == BOOT_REQUEST_MARKER &&
                     RTC->BKP1R == ~BOOT_REQUEST_MARKER;
    RTC->BKP0R = 0U;
    RTC->BKP1R = 0U;
    PWR->CR1 &= ~PWR_CR1_DBP;
    return requested;
}

bool BootPlatform_PrepareReset(uint8_t mode)
{
    if (!BackupWriteAccess())
    {
        return false;
    }
    uint32_t marker = mode == 1U ? BOOT_REQUEST_MARKER : 0U;
    uint32_t complement = mode == 1U ? ~BOOT_REQUEST_MARKER : 0U;
    RTC->BKP0R = marker;
    RTC->BKP1R = complement;
    bool ok = RTC->BKP0R == marker && RTC->BKP1R == complement;
    PWR->CR1 &= ~PWR_CR1_DBP;
    return ok;
}

extern void Boot_StartApplication(uint32_t stack, uint32_t reset) __attribute__((noreturn));

/* Entrega a CPU como apos um reset. Os pull-downs das saidas continuam. */
void BootPlatform_Jump(Boot_AppVectors vectors)
{
    __disable_irq();
    SysTick->CTRL = 0U;
    SysTick->LOAD = 0U;
    SysTick->VAL = 0U;
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk | SCB_ICSR_PENDSVCLR_Msk;

    /* PA0/PA1 voltam a entrada antes de desligar a UART4. */
    GPIOA->MODER &= ~0xFU;
    GPIOA->AFR[0] &= ~0xFFU;
    RCC->APB1RSTR |= RCC_APB1RSTR_UART4RST;
    RCC->APB1RSTR &= ~RCC_APB1RSTR_UART4RST;
    RCC->APB1ENR &= ~(RCC_APB1ENR_UART4EN | RCC_APB1ENR_PWREN | RCC_APB1ENR_RTCEN);
    RCC->DCKCFGR2 &= ~RCC_DCKCFGR2_UART4SEL;

    SCB->VTOR = BOOT_APP_ADDRESS;
    __DSB();
    __ISB();
    Boot_StartApplication(vectors.stack, vectors.reset);
}
