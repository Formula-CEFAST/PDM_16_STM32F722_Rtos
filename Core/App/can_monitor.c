/*
 * can_monitor.c
 *
 * Guarda a ultima mensagem CAN recebida de cada ID. So le: nao muda o que a PDM faz.
 */

#include "can_monitor.h"
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"

static CanMonitor_Entry entries[CAN_MONITOR_MAX_IDS];
static volatile uint8_t entryCount;
static volatile bool full;

void CanMonitor_OnFrame(const CAN_RxHeaderTypeDef *header, const uint8_t data[8])
{
    const uint32_t id = (header->IDE == CAN_ID_EXT) ? (header->ExtId | CAN_MONITOR_EXTENDED)
                                                    : header->StdId;
    uint8_t i = 0u;

    while (i < entryCount && entries[i].id != id)
        ++i;
    if (i == CAN_MONITOR_MAX_IDS)
    {
        full = true;
        return;
    }

    CanMonitor_Entry *entry = &entries[i];
    entry->id = id;
    entry->tick = HAL_GetTick();
    entry->count++;
    entry->length = (header->DLC > 8u) ? 8u : (uint8_t)header->DLC;
    memcpy(entry->data, data, sizeof(entry->data));
    if (i == entryCount)
        entryCount = i + 1u;
}

uint8_t CanMonitor_Count(void)
{
    return entryCount;
}

bool CanMonitor_IsFull(void)
{
    return full;
}

bool CanMonitor_Get(uint8_t index, CanMonitor_Entry *entry)
{
    if (index >= entryCount)
        return false;
    /* A interrupcao da CAN (prioridade 5) espera a copia terminar. */
    taskENTER_CRITICAL();
    *entry = entries[index];
    taskEXIT_CRITICAL();
    return true;
}

bool CanMonitor_Find(uint32_t id, CanMonitor_Entry *entry)
{
    for (uint8_t i = 0u; i < entryCount; ++i)
    {
        if (entries[i].id == id)           /* o ID de uma posicao ocupada nunca muda */
            return CanMonitor_Get(i, entry);
    }
    return false;
}
