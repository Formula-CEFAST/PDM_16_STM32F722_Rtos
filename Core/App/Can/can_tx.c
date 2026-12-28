/*
 * can_tx.c
 *
 * Envio pela CAN que nunca espera e nao mexe na recepcao. Em can.c:
 * - AutoRetransmission desligado: o hardware tenta cada mensagem uma vez so.
 * - AutoBusOff ligado: depois de muitos erros de envio o chip sai da CAN e para tambem de receber.
 *   Com isso ele volta sozinho quando o barramento fica livre.
 */

#include "can_tx.h"
#include "can.h"
#include <stdbool.h>

static volatile bool enabled;
static volatile CanTx_State state;

static bool WasSent(uint32_t mailbox)
{
    const uint32_t tsr = hcan1.Instance->TSR;

    return ((mailbox == CAN_TX_MAILBOX0) && (tsr & CAN_TSR_TXOK0) != 0u) ||
           ((mailbox == CAN_TX_MAILBOX1) && (tsr & CAN_TSR_TXOK1) != 0u) ||
           ((mailbox == CAN_TX_MAILBOX2) && (tsr & CAN_TSR_TXOK2) != 0u);
}

void CanTx_Enable(void)
{
    enabled = true;
}

void CanTx_SetState(CanTx_State newState)
{
    state = newState;
}

CanTx_State CanTx_GetState(void)
{
    return state;
}

void CanTx_Send(CanTx_Slot *slot, uint16_t id, const uint8_t data[8])
{
    const CAN_TxHeaderTypeDef header = {
        .StdId = id, .IDE = CAN_ID_STD, .RTR = CAN_RTR_DATA, .DLC = 8u, .TransmitGlobalTime = DISABLE,
    };

    if (!enabled)
        return;

    if (slot->mailbox != 0u)
    {
        const bool pending = HAL_CAN_IsTxMessagePending(&hcan1, slot->mailbox) != 0u;

        if (!pending && WasSent(slot->mailbox))
        {
            slot->failures = 0u;
            slot->state = CAN_TX_OK;
        }
        else if (slot->failures < CAN_TX_FAIL_LIMIT && ++slot->failures == CAN_TX_FAIL_LIMIT)
            slot->state = CAN_TX_FAILING;

        if (pending)
        {
            (void)HAL_CAN_AbortTxRequest(&hcan1, slot->mailbox);
            if (HAL_CAN_IsTxMessagePending(&hcan1, slot->mailbox) != 0u)
                return;                /* esta saindo agora: tenta na proxima volta */
        }
    }
    if (HAL_CAN_AddTxMessage(&hcan1, &header, data, &slot->mailbox) != HAL_OK)
        slot->mailbox = 0u;
}
