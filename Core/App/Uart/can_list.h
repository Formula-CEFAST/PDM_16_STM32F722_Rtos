#ifndef APP_CAN_LIST_H_
#define APP_CAN_LIST_H_

#include "BootProtocol/boot_protocol.h"

#define CAN_LIST_COMMAND     0x12u     /* a resposta usa 0x92 */
#define CAN_LIST_HEADER_SIZE 3u        /* total de IDs, posicao inicial, tabela cheia */
#define CAN_LIST_ENTRY_SIZE  17u       /* id (4), tamanho, dados (8), contagem (2), idade em ms (2) */
#define CAN_LIST_PER_FRAME   14u
#define CAN_LIST_MAX_PAYLOAD (CAN_LIST_HEADER_SIZE + CAN_LIST_PER_FRAME * CAN_LIST_ENTRY_SIZE)

/* Pedido: 1 byte, a posicao inicial. Responde ate 14 IDs a partir dela. */
void CanList_OnRequest(const Boot_FrameView *request);

#endif /* APP_CAN_LIST_H_ */
