#ifndef APP_VERSION_LINK_H_
#define APP_VERSION_LINK_H_

#include "BootProtocol/boot_protocol.h"

#define VERSION_COMMAND 0x18u          /* a resposta usa 0x98 */

/* Diz ao PC qual firmware esta na placa. So le. */
void VersionLink_OnRequest(const Boot_FrameView *request);

#endif /* APP_VERSION_LINK_H_ */
