#ifndef APP_BOOT_SERVICE_H_
#define APP_BOOT_SERVICE_H_

#include "BootProtocol/boot_protocol.h"

/* Trata o pedido de entrar no bootloader. Reinicia a PDM se for aceito. */
void BootService_OnResetRequest(const Boot_FrameView *request);

#endif /* APP_BOOT_SERVICE_H_ */
