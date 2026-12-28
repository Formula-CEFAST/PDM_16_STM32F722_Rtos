#ifndef APP_CAN_TEST_H_
#define APP_CAN_TEST_H_

/* So existe no firmware de teste, compilado com PDM_CAN_LOOPBACK. Nunca use no carro: a CAN fica
   ligada nela mesma e nao fala com a Megasquirt. */
#ifdef PDM_CAN_LOOPBACK

#ifndef PDM_CORRENTE_SIMULADA
#error "PDM_CAN_LOOPBACK precisa de PDM_CORRENTE_SIMULADA, que marca o firmware como de teste"
#endif

#include <stdbool.h>
#include <stdint.h>
#include "BootProtocol/boot_protocol.h"

#define CAN_TEST_COMMAND  0x1Au
#define CAN_TEST_HOLD_MS  4000u        /* depois disso a tarefa se solta sozinha */

void CanTest_OnRequest(const Boot_FrameView *request);

/* Chame em toda mensagem recebida: mede o intervalo e o contador das mensagens da PDM. */
void CanTest_OnFrame(uint32_t id, const uint8_t data[8]);

uint8_t CanTest_FakeShorts(void);

/* A tarefa (Heartbeat_Task) tem de ficar presa agora? */
bool CanTest_IsHeld(uint32_t task);

#endif
#endif /* APP_CAN_TEST_H_ */
