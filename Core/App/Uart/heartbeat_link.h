#ifndef APP_HEARTBEAT_LINK_H_
#define APP_HEARTBEAT_LINK_H_

#include "BootProtocol/boot_protocol.h"

#define HEARTBEAT_COMMAND 0x19u        /* a resposta usa 0x99 */

/* Diz ao PC quais tarefas pararam e se a mensagem da CAN esta saindo. So le. */
void HeartbeatLink_OnRequest(const Boot_FrameView *request);

#endif /* APP_HEARTBEAT_LINK_H_ */
