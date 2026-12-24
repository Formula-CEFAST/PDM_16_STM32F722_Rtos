#ifndef PDM_BOOT_PLATFORM_H
#define PDM_BOOT_PLATFORM_H

#include "boot_update.h"

/* RTC BKP0R/BKP1R sao reservados para o pedido de ficar no bootloader.
   O pedido vale para um unico reset. */
bool BootPlatform_ConsumeRequest(void);
bool BootPlatform_PrepareReset(uint8_t mode);
void BootPlatform_Jump(Boot_AppVectors vectors) __attribute__((noreturn));

#endif
