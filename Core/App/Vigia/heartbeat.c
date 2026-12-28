/* Regras da vigia. Sem HAL, para testar no PC. */

#include "heartbeat.h"
#include "Uart/can_test.h"

static volatile uint32_t laps[HEARTBEAT_TASKS];    /* cada tarefa so escreve o seu */
static uint32_t seen[HEARTBEAT_TASKS];
static uint8_t  missed[HEARTBEAT_TASKS];
static volatile uint8_t stopped;
static volatile uint8_t stoppedEver;

void Heartbeat_Alive(Heartbeat_Task task)
{
#ifdef PDM_CAN_LOOPBACK
    while (CanTest_IsHeld(task)) { }   /* teste: a tarefa fica mesmo presa em um laco */
#endif
    laps[task]++;
}

uint8_t Heartbeat_Check(void)
{
    uint8_t now = 0u;

    for (uint32_t i = 0u; i < HEARTBEAT_TASKS; ++i)
    {
        const uint32_t current = laps[i];

        if (current != seen[i])
            missed[i] = 0u;
        else if (missed[i] < HEARTBEAT_LIMIT)
            missed[i]++;
        seen[i] = current;
        if (missed[i] >= HEARTBEAT_LIMIT)
            now |= (uint8_t)(1u << i);
    }
    stopped = now;
    stoppedEver |= now;
    return now;
}

uint8_t Heartbeat_Stopped(void)
{
    return stopped;
}

uint8_t Heartbeat_StoppedEver(void)
{
    return stoppedEver;
}
