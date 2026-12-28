/*
 * boot_service.c
 *
 * Unico comando aceito: RESET com modo 1 (ir para o bootloader).
 * E recusado enquanto alguma saida controlada estiver ligada ou comandada.
 * As saidas AlwaysOn nao contam.
 */

#include "boot_service.h"
#include "telemetry.h"
#include "uart_link.h"
#include "main.h"
#include "cmsis_os.h"
#include "FreeRTOS.h"
#include "task.h"
#include "app_data.h"
#include "Saidas/driver_cfg.h"
#include "Saidas/output_protection.h"
#include "BootProtocol/boot_config.h"

#define STATUS_OK               0u
#define STATUS_INVALID_ARGUMENT 2u
#define STATUS_FLASH_ERROR      4u
#define STATUS_OUTPUT_ACTIVE    9u

/* Olha o comando recebido e tambem o que os timers e pinos estao fazendo. */
bool BootService_AnyOutputActive(void)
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
    if (OutputProtection_AnyCut())
        return true;                   /* em 0 agora, mas pode religar sozinha */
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
    (void)UartLink_Send(BOOT_CMD_RESET | BOOT_PROTOCOL_RESPONSE_FLAG, request->sequence,
                        payload, sizeof(payload));
}

void BootService_OnResetRequest(const Boot_FrameView *request)
{
    const uint8_t mode = (request->payload_length == 1u) ? request->payload[0] : 0xFFu;

    /* A telemetria para, para nao se misturar com a resposta. O painel a religa. */
    Telemetry_Stop();
    while (UartLink_IsBusy())
        osDelay(1);

    if (mode != 1u)
    {
        SendResponse(request, STATUS_INVALID_ARGUMENT, mode);
        return;
    }

    /* Com as tarefas paradas, nenhuma saida liga entre a checagem e o reset. */
    vTaskSuspendAll();
    uint8_t status = STATUS_OUTPUT_ACTIVE;
    if (!BootService_AnyOutputActive())
        status = RequestBootloader() ? STATUS_OK : STATUS_FLASH_ERROR;
    SendResponse(request, status, mode);
    if (status == STATUS_OK)
    {
        UartLink_WaitSent();
        NVIC_SystemReset();
    }
    (void)xTaskResumeAll();
}
