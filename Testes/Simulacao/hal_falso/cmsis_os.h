#pragma once
#include <stdint.h>
typedef void *osSemaphoreId_t;
typedef void *osThreadId_t;
typedef int osPriority_t;
typedef int StaticTask_t;
typedef struct
{
    const char *name;
    void *cb_mem, *stack_mem;
    uint32_t cb_size, stack_size;
    osPriority_t priority;
} osThreadAttr_t;
enum { osPriorityHigh = 40, osPriorityRealtime = 48 };
void osDelay(uint32_t ms);
#define osFlagsWaitAny 0u
#define osWaitForever  0xFFFFFFFFu
osThreadId_t osThreadNew(void (*task)(void *), void *argument, const osThreadAttr_t *attributes);
uint32_t osThreadFlagsSet(osThreadId_t thread, uint32_t flags);
uint32_t osThreadFlagsWait(uint32_t flags, uint32_t options, uint32_t timeout);
