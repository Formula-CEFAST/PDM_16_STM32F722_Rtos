#ifndef APP_TELEMETRY_H_
#define APP_TELEMETRY_H_

#include <stdint.h>
#include "telemetry_packet.h"

#define TELEMETRY_COMMAND    0x10u   /* pedido do PC, sem dados; a resposta usa 0x90 */
#define TELEMETRY_PERIOD_MS  100u
#define TELEMETRY_TIMEOUT_MS 3000u   /* sem novo pedido, para de enviar */

/* Chame quando chegar um pedido: liga ou renova o envio. */
void Telemetry_OnRequest(void);

void Telemetry_Stop(void);

/* Envia se estiver na hora. Devolve quantos ticks esperar ate a proxima chamada. */
uint32_t Telemetry_Service(void);

#endif /* APP_TELEMETRY_H_ */
