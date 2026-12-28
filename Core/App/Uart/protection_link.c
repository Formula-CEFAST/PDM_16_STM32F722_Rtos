/* Pedidos do PC para a protecao de sobrecorrente. O estado vai na telemetria. */

#include "protection_link.h"
#include "uart_link.h"
#include "cmsis_os.h"
#include "Saidas/output_protection.h"

enum { ACTION_REARM = 0u, ACTION_CLEAR = 1u };
enum { STATUS_OK = 0u, STATUS_INVALID = 2u };

/* Pedido: acao, saidas (bit 0 = PC7, 1 = PC6, 2 = PB14, 3 = PC8). */
void ProtectionLink_OnRequest(const Boot_FrameView *request)
{
    uint8_t status = STATUS_INVALID;

    if (request->payload_length == 2u && request->payload[0] <= ACTION_CLEAR &&
        request->payload[1] < (1u << PROTECTED_OUTPUTS))
    {
        if (request->payload[0] == ACTION_REARM)
            OutputProtection_RequestRearm(request->payload[1]);
        else
            OutputProtection_RequestClear(request->payload[1]);
        status = STATUS_OK;
    }
    while (UartLink_IsBusy())
        osDelay(1);
    (void)UartLink_Send(PROTECTION_COMMAND | BOOT_PROTOCOL_RESPONSE_FLAG, request->sequence,
                        &status, sizeof(status));
}
