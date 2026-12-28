#ifndef APP_CAN_TX_H_
#define APP_CAN_TX_H_

#include <stdint.h>

typedef enum
{
    CAN_TX_WAITING = 0,                /* a CAN ainda nao iniciou, ou nada foi enviado */
    CAN_TX_OK,
    CAN_TX_FAILING                     /* CAN_TX_FAIL_LIMIT envios seguidos sem ninguem confirmar */
} CanTx_State;

#define CAN_TX_FAIL_LIMIT 10u          /* perder um envio na disputa do barramento e normal */

/* Um por mensagem, comecando em zero. So ha 3 caixas de envio: no maximo 3 mensagens por vez. */
typedef struct
{
    uint32_t    mailbox;               /* do ultimo envio; 0 = nenhum */
    uint8_t     failures;
    CanTx_State state;
} CanTx_Slot;

/* Chame depois que a CAN iniciou. Antes disso, CanTx_Send nao faz nada. */
void CanTx_Enable(void);

/* Envia 8 bytes sem esperar. Se o envio anterior deste slot ainda nao saiu, cancela ele: nunca
   acumula. Chame sempre da mesma tarefa. */
void CanTx_Send(CanTx_Slot *slot, uint16_t id, const uint8_t data[8]);

/* Estado da mensagem principal, para mostrar no PC. */
void CanTx_SetState(CanTx_State state);
CanTx_State CanTx_GetState(void);

#endif /* APP_CAN_TX_H_ */
