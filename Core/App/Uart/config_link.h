#ifndef APP_CONFIG_LINK_H_
#define APP_CONFIG_LINK_H_

#include "BootProtocol/boot_protocol.h"

#define CONFIG_READ_COMMAND  0x13u
#define CONFIG_WRITE_COMMAND 0x14u    /* so guarda na RAM */
#define CONFIG_SAVE_COMMAND  0x15u    /* confere, grava na Flash e passa a usar */

void ConfigLink_OnRead(const Boot_FrameView *request);
void ConfigLink_OnWrite(const Boot_FrameView *request);
void ConfigLink_OnSave(const Boot_FrameView *request);

#endif /* APP_CONFIG_LINK_H_ */
