/*
 * can_list.c
 *
 * Envia ao PC as mensagens CAN guardadas pelo can_monitor.c.
 */

#include "can_list.h"
#include <string.h>
#include "uart_link.h"
#include "Can/can_monitor.h"
#include "cmsis_os.h"

static uint8_t payload[CAN_LIST_MAX_PAYLOAD];

static uint8_t *PutU16(uint8_t *out, uint16_t value)
{
    *out++ = (uint8_t)value;
    *out++ = (uint8_t)(value >> 8);
    return out;
}

void CanList_OnRequest(const Boot_FrameView *request)
{
    const uint8_t first = (request->payload_length == 1u) ? request->payload[0] : 0u;
    uint8_t *out = payload;

    *out++ = CanMonitor_Count();
    *out++ = first;
    *out++ = CanMonitor_IsFull() ? 1u : 0u;

    CanMonitor_Entry entry;
    for (uint32_t i = 0u; i < CAN_LIST_PER_FRAME && CanMonitor_Get((uint8_t)(first + i), &entry); ++i)
    {
        const uint32_t age = HAL_GetTick() - entry.tick;

        out = PutU16(out, (uint16_t)entry.id);
        out = PutU16(out, (uint16_t)(entry.id >> 16));
        *out++ = entry.length;
        memcpy(out, entry.data, sizeof(entry.data));
        out += sizeof(entry.data);
        out = PutU16(out, entry.count);
        out = PutU16(out, (age > 65535u) ? 65535u : (uint16_t)age);
    }

    while (UartLink_IsBusy())
        osDelay(1);
    (void)UartLink_Send(CAN_LIST_COMMAND | BOOT_PROTOCOL_RESPONSE_FLAG, request->sequence,
                        payload, (uint16_t)(out - payload));
}
