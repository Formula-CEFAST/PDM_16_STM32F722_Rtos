/*
 * can_test.c
 *
 * Firmware de teste com a CAN em loopback: o que a PDM envia volta pela recepcao normal. O PC forca
 * o que nao da para causar na bancada e confere as mensagens. Bytes em Docs/CAN.md.
 */

#include "can_test.h"

#ifdef PDM_CAN_LOOPBACK

#include "uart_link.h"
#include "can.h"
#include "cmsis_os.h"
#include "FreeRTOS.h"
#include "task.h"
#include "Can/can_tx.h"
#include "Can/pdm_messages.h"
#include "Vigia/heartbeat.h"
#include <string.h>

enum { ACTION_HOLD = 0u, ACTION_SHORTS = 1u, ACTION_SEND = 2u, ACTION_CLEAR = 3u, ACTION_READ = 4u };
enum { STATUS_OK = 0u, STATUS_INVALID = 2u };

typedef struct
{
    uint32_t last;
    uint16_t frames, minMs, maxMs, skipped;   /* skipped: vezes que o contador nao somou 1 */
    uint8_t  counter;
} Stats;

#define MEASURED 3u
static const uint16_t measuredId[MEASURED] = { PDM_CAN_STATUS_ID, PDM_CAN_CURRENTS_ID, PDM_CAN_BOARD_ID };
static Stats stats[MEASURED];          /* so a interrupcao da CAN escreve, menos no CLEAR */
static volatile uint8_t heldTasks;
static volatile uint32_t heldSince;
static volatile uint8_t shorts;

uint8_t CanTest_FakeShorts(void)
{
    return shorts;
}

bool CanTest_IsHeld(uint32_t task)
{
    return (heldTasks & (1u << task)) != 0u && (HAL_GetTick() - heldSince) < CAN_TEST_HOLD_MS;
}

void CanTest_OnFrame(uint32_t id, const uint8_t data[8])
{
    uint32_t i = 0u;
    while (i < MEASURED && measuredId[i] != id)
        ++i;
    if (i == MEASURED)
        return;

    Stats *const s = &stats[i];
    const uint32_t now = HAL_GetTick();
    if (s->frames > 0u)
    {
        const uint16_t interval = (uint16_t)(now - s->last);
        if (interval < s->minMs)
            s->minMs = interval;
        if (interval > s->maxMs)
            s->maxMs = interval;
        if (id == PDM_CAN_STATUS_ID && data[0] != (uint8_t)(s->counter + 1u))
            s->skipped++;
    }
    s->counter = data[0];
    s->last = now;
    s->frames++;
}

static void Clear(void)
{
    memset(stats, 0, sizeof(stats));
    for (uint32_t i = 0u; i < MEASURED; ++i)
        stats[i].minMs = UINT16_MAX;
}

/* Pedidos:
   0 tarefas          prende as tarefas (bit = Heartbeat_Task) por 4 s
   1 curtos           soma estes curtos com o +12 V (bit n = SWn+1)
   2 ID (u16), 8 bytes  envia esta mensagem, que volta como se fosse da Megasquirt
   3                  zera as medidas
   4                  le: estado, MCR, BTR e ESR da CAN (u32), e de 102, 103 e 105 (u16): mensagens,
                      menor e maior intervalo, saltos do contador */
void CanTest_OnRequest(const Boot_FrameView *request)
{
    static CanTx_Slot slot;
    const uint8_t *const p = request->payload;
    const uint16_t length = request->payload_length;
    uint8_t response[1u + 12u + 8u * MEASURED] = { STATUS_OK };
    uint16_t size = 1u;

    if (length == 2u && p[0] == ACTION_HOLD && p[1] < (1u << HEARTBEAT_TASKS))
    {
        heldSince = HAL_GetTick();
        heldTasks = p[1];
    }
    else if (length == 2u && p[0] == ACTION_SHORTS && p[1] < 16u)
        shorts = p[1];
    else if (length == 11u && p[0] == ACTION_SEND)
    {
        taskENTER_CRITICAL();          /* a vigia tambem envia: as duas nao podem escolher a mesma caixa */
        CanTx_Send(&slot, (uint16_t)(p[1] | (p[2] << 8)), &p[3]);
        taskEXIT_CRITICAL();
    }
    else if (length == 1u && p[0] == ACTION_CLEAR)
    {
        taskENTER_CRITICAL();
        Clear();
        taskEXIT_CRITICAL();
    }
    else if (length == 1u && p[0] == ACTION_READ)
    {
        const uint32_t registers[3] = { hcan1.Instance->MCR, hcan1.Instance->BTR, hcan1.Instance->ESR };
        memcpy(&response[1], registers, sizeof(registers));
        taskENTER_CRITICAL();
        for (uint32_t i = 0u; i < MEASURED; ++i)
        {
            const uint16_t values[4] = { stats[i].frames, stats[i].minMs, stats[i].maxMs, stats[i].skipped };
            memcpy(&response[13u + 8u * i], values, sizeof(values));
        }
        taskEXIT_CRITICAL();
        size = sizeof(response);
    }
    else
        response[0] = STATUS_INVALID;

    while (UartLink_IsBusy())
        osDelay(1);
    (void)UartLink_Send(CAN_TEST_COMMAND | BOOT_PROTOCOL_RESPONSE_FLAG, request->sequence, response, size);
}

#endif
