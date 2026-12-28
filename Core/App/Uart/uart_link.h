#ifndef APP_UART_LINK_H_
#define APP_UART_LINK_H_

#include <stdbool.h>
#include <stdint.h>

/* Dono da UART4: recebe os pedidos do PC e envia quadros por interrupcao. */
void UartLink_Init(void);

/* Copia e comeca a enviar. Nao espera: devolve false se ainda ha um quadro saindo. */
bool UartLink_Send(uint8_t command, uint16_t sequence, const uint8_t *payload, uint16_t length);

bool UartLink_IsBusy(void);

/* true: a UART passa na frente das outras tarefas, para responder mesmo com uma delas presa. */
void UartLink_SetUrgent(bool urgent);

/* Espera o ultimo bit sair do pino. */
void UartLink_WaitSent(void);

#endif /* APP_UART_LINK_H_ */
