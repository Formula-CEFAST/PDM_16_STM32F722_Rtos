#ifndef APP_PROTECTION_LINK_H_
#define APP_PROTECTION_LINK_H_

#include "BootProtocol/boot_protocol.h"

#define PROTECTION_COMMAND 0x16u       /* a resposta usa 0x96 */

/* Rearma saidas bloqueadas pela sobrecorrente, ou zera o historico delas. */
void ProtectionLink_OnRequest(const Boot_FrameView *request);

#endif /* APP_PROTECTION_LINK_H_ */
