#ifndef APP_BOOT_SERVICE_H_
#define APP_BOOT_SERVICE_H_

#include <stdbool.h>
#include "BootProtocol/boot_protocol.h"

/* Alguma saida controlada ligada ou comandada. As AlwaysOn nao contam. */
bool BootService_AnyOutputActive(void);

/* Trata o pedido de entrar no bootloader. Reinicia a PDM se for aceito. */
void BootService_OnResetRequest(const Boot_FrameView *request);

#endif /* APP_BOOT_SERVICE_H_ */
