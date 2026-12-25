#ifndef APP_OUTPUT_TEST_H_
#define APP_OUTPUT_TEST_H_

#include <stdbool.h>
#include <stdint.h>
#include "BootProtocol/boot_protocol.h"

#define OUTPUT_TEST_COMMAND    0x11u   /* a resposta usa 0x91 */
#define OUTPUT_TEST_TIMEOUT_MS 1000u   /* sem comando do PC, as saidas voltam para a CAN */

void OutputTest_OnRequest(const Boot_FrameView *request);

/* true se o painel manda neste canal; *duty recebe 0 a 100. */
bool OutputTest_GetDuty(uint8_t channel, uint8_t *duty);

#endif /* APP_OUTPUT_TEST_H_ */
