/*
 * output_test.c
 *
 * Modo de teste: o painel no PC comanda algumas saidas pela UART.
 * O limite de tempo, a lista de saidas e a recusa com motor ligado ficam aqui,
 * para valer mesmo se o PC travar ou o cabo soltar.
 */

#include "output_test.h"
#include "uart_link.h"
#include "main.h"
#include "cmsis_os.h"
#include "FreeRTOS.h"
#include "task.h"
#include "Can/can_monitor.h"
#include "Can/can_manager.h"

#define CHANNELS         8u
/* Canais: 2 = PC7, 3 = PC6, 4 = PB14 (o PB12 acompanha), 5 = PC8 */
#define ALLOWED_CHANNELS 0x3Cu
#define REQUEST_SIZE     (2u + CHANNELS)      /* acao, canais, duty de cada canal */
#define RPM_MAX_AGE_MS   2000u

enum { ACTION_EXIT = 0u, ACTION_ENTER = 1u, ACTION_APPLY = 2u };
enum { STATUS_OK = 0u, STATUS_NOT_ACTIVE = 1u, STATUS_INVALID = 2u, STATUS_ENGINE_ON = 3u };

static volatile bool active;
static volatile uint32_t lastCommand;
static volatile uint8_t channelMask;
static volatile uint8_t channelDuty[CHANNELS];

/* Megasquirt: rotacao nos bytes 6 e 7 da primeira mensagem do grupo. */
static bool EngineRunning(void)
{
    CanMonitor_Entry frame;
    return CanMonitor_Find(MEGACANID, &frame) && frame.length == 8u &&
           (HAL_GetTick() - frame.tick) < RPM_MAX_AGE_MS &&
           (frame.data[6] | frame.data[7]) != 0u;
}

bool OutputTest_GetDuty(uint8_t channel, uint8_t *duty)
{
    bool controlled = false;

    taskENTER_CRITICAL();
    if (active && (HAL_GetTick() - lastCommand) >= OUTPUT_TEST_TIMEOUT_MS)
        active = false;                /* so volta com um novo ENTER */
    if (active && channel < CHANNELS && (channelMask & (1u << channel)) != 0u)
    {
        *duty = channelDuty[channel];
        controlled = true;
    }
    taskEXIT_CRITICAL();
    return controlled;
}

static uint8_t Handle(const uint8_t *payload, uint16_t length)
{
    if (length != REQUEST_SIZE || payload[0] > ACTION_APPLY)
        return STATUS_INVALID;
    if (payload[0] == ACTION_EXIT)
    {
        active = false;
        return STATUS_OK;
    }

    const uint8_t mask = payload[1];
    if ((mask & ~ALLOWED_CHANNELS) != 0u || (payload[0] == ACTION_ENTER && mask != 0u))
        return STATUS_INVALID;
    for (uint32_t i = 0u; i < CHANNELS; ++i)
    {
        if (payload[2u + i] > 100u)
            return STATUS_INVALID;
    }
    if (EngineRunning())
    {
        active = false;
        return STATUS_ENGINE_ON;
    }

    uint8_t status = STATUS_OK;
    taskENTER_CRITICAL();
    if (active && (HAL_GetTick() - lastCommand) >= OUTPUT_TEST_TIMEOUT_MS)
        active = false;
    if (payload[0] == ACTION_ENTER || active)
    {
        channelMask = mask;
        for (uint32_t i = 0u; i < CHANNELS; ++i)
            channelDuty[i] = payload[2u + i];
        lastCommand = HAL_GetTick();
        active = true;
    }
    else
    {
        status = STATUS_NOT_ACTIVE;
    }
    taskEXIT_CRITICAL();
    return status;
}

void OutputTest_OnRequest(const Boot_FrameView *request)
{
    const uint8_t status = Handle(request->payload, request->payload_length);

    while (UartLink_IsBusy())
        osDelay(1);
    (void)UartLink_Send(OUTPUT_TEST_COMMAND | BOOT_PROTOCOL_RESPONSE_FLAG, request->sequence,
                        &status, sizeof(status));
}
