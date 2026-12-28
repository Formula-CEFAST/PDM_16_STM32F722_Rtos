/* Estado da vigia para o PC. Bytes em Uart/README.md. */

#include "heartbeat_link.h"
#include "uart_link.h"
#include "Can/can_tx.h"
#include "Vigia/heartbeat.h"
#include "cmsis_os.h"

#define FORMAT 1u                      /* so acrescente campos no fim */

void HeartbeatLink_OnRequest(const Boot_FrameView *request)
{
    const uint8_t response[4] = {
        FORMAT, Heartbeat_Stopped(), Heartbeat_StoppedEver(), (uint8_t)CanTx_GetState(),
    };

    while (UartLink_IsBusy())
        osDelay(1);
    (void)UartLink_Send(HEARTBEAT_COMMAND | BOOT_PROTOCOL_RESPONSE_FLAG, request->sequence,
                        response, sizeof(response));
}
