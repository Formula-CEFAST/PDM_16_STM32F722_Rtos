/*
 * current_sim.c
 *
 * Firmware de teste: o PC escolhe a corrente que a protecao enxerga, para testar o corte sem
 * nenhum atuador. O instante e a validade da leitura continuam vindo do ADC2.
 */

#include "current_sim.h"

#ifdef PDM_CORRENTE_SIMULADA

#include "uart_link.h"
#include "main.h"
#include "cmsis_os.h"
#include "FreeRTOS.h"
#include "task.h"
#include <string.h>

#define SENSES       4u
#define REAL_READING 0xFFFFu
#define ADC_MAX      4095u

enum { STATUS_OK = 0u, STATUS_INVALID = 2u };

static uint16_t simulated[SENSES] = { REAL_READING, REAL_READING, REAL_READING, REAL_READING };
static uint32_t lastCommand;

void CurrentSim_Apply(uint16_t value[SENSES])
{
    taskENTER_CRITICAL();
    if ((HAL_GetTick() - lastCommand) < CURRENT_SIM_TIMEOUT_MS)
    {
        for (uint32_t i = 0u; i < SENSES; ++i)
        {
            if (simulated[i] != REAL_READING)
                value[i] = simulated[i];
        }
    }
    taskEXIT_CRITICAL();
}

/* Pedido: contagens de SW1 a SW4 (4 x u16). 0xFFFF = leitura de verdade. */
void CurrentSim_OnRequest(const Boot_FrameView *request)
{
    uint16_t next[SENSES];
    uint8_t status = (request->payload_length == sizeof(next)) ? STATUS_OK : STATUS_INVALID;

    if (status == STATUS_OK)
    {
        memcpy(next, request->payload, sizeof(next));
        for (uint32_t i = 0u; i < SENSES; ++i)
        {
            if (next[i] > ADC_MAX && next[i] != REAL_READING)
                status = STATUS_INVALID;
        }
    }
    if (status == STATUS_OK)
    {
        taskENTER_CRITICAL();
        memcpy(simulated, next, sizeof(simulated));
        lastCommand = HAL_GetTick();
        taskEXIT_CRITICAL();
    }
    while (UartLink_IsBusy())
        osDelay(1);
    (void)UartLink_Send(CURRENT_SIM_COMMAND | BOOT_PROTOCOL_RESPONSE_FLAG, request->sequence,
                        &status, sizeof(status));
}

#endif
