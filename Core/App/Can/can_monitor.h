#ifndef APP_CAN_MONITOR_H_
#define APP_CAN_MONITOR_H_

#include <stdbool.h>
#include <stdint.h>
#include "can.h"

#define CAN_MONITOR_MAX_IDS  32u
#define CAN_MONITOR_EXTENDED 0x80000000u    /* marca um ID de 29 bits */

typedef struct
{
    uint32_t id;
    uint32_t tick;       /* HAL_GetTick() da ultima chegada */
    uint16_t count;      /* quantas chegaram; volta a 0 depois de 65535 */
    uint8_t  length;
    uint8_t  data[8];
} CanMonitor_Entry;

/* Chame na interrupcao de recepcao, para toda mensagem. */
void CanMonitor_OnFrame(const CAN_RxHeaderTypeDef *header, const uint8_t data[8]);

uint8_t CanMonitor_Count(void);

/* true se chegou algum ID que nao coube na tabela. */
bool CanMonitor_IsFull(void);

bool CanMonitor_Get(uint8_t index, CanMonitor_Entry *entry);
bool CanMonitor_Find(uint32_t id, CanMonitor_Entry *entry);

#endif /* APP_CAN_MONITOR_H_ */
