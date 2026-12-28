#ifndef APP_CURRENT_SIM_H_
#define APP_CURRENT_SIM_H_

/* So existe no firmware de teste, compilado com PDM_CORRENTE_SIMULADA. Nunca use no carro. */
#ifdef PDM_CORRENTE_SIMULADA

#include <stdint.h>
#include "BootProtocol/boot_protocol.h"

#define CURRENT_SIM_COMMAND    0x17u
#define CURRENT_SIM_TIMEOUT_MS 1000u   /* sem repetir o comando, volta a leitura de verdade */

void CurrentSim_OnRequest(const Boot_FrameView *request);

/* Troca a leitura de SW1 a SW4 pela que o PC mandou. Chame antes da protecao. */
void CurrentSim_Apply(uint16_t value[4]);

#endif
#endif /* APP_CURRENT_SIM_H_ */
