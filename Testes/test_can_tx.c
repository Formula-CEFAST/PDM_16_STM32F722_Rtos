/* Envio pela CAN com o barramento bom, sem ACK, desligado e ausente. Rodado pelo test_output_logic.py. */

#include "Can/can_tx.h"
#include "can.h"
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

/* STUCK: a mensagem nunca sai da caixa, como em bus-off ou com o barramento preso.
   LOCKED: alem disso, o cancelamento demora, como no meio de um envio. */
typedef enum { GOOD, NO_ACK, STUCK, LOCKED } Bus;

static CAN_TypeDef registers;
CAN_HandleTypeDef hcan1 = { &registers };
static Bus bus;
static uint32_t used, requests, aborts;
static uint32_t firstBox;              /* a primeira caixa que o hardware entrega */
static uint8_t  lastData[8];
static CanTx_Slot slot;

uint32_t HAL_CAN_IsTxMessagePending(const CAN_HandleTypeDef *hcan, uint32_t mailboxes)
{
    (void)hcan;
    return (used & mailboxes) != 0u;
}

HAL_StatusTypeDef HAL_CAN_AbortTxRequest(CAN_HandleTypeDef *hcan, uint32_t mailboxes)
{
    (void)hcan;
    aborts++;
    if (bus != LOCKED)
        used &= ~mailboxes;
    return HAL_OK;
}

HAL_StatusTypeDef HAL_CAN_AddTxMessage(CAN_HandleTypeDef *hcan, const CAN_TxHeaderTypeDef *header,
                                       const uint8_t data[], uint32_t *mailbox)
{
    uint32_t box = firstBox;

    assert(hcan == &hcan1 && header->StdId == 102u && header->DLC == 8u && header->IDE == CAN_ID_STD);
    assert(used == 0u);                /* nunca mais de uma mensagem esperando por slot */
    requests++;
    memcpy(lastData, data, 8u);
    registers.TSR &= ~(CAN_TSR_TXOK0 << (8u * box));
    if (bus == GOOD)
        registers.TSR |= CAN_TSR_TXOK0 << (8u * box);
    else if (bus != NO_ACK)
        used |= 1u << box;
    *mailbox = 1u << box;
    return HAL_OK;
}

static void Send(uint32_t times)
{
    static uint8_t data[8];
    while (times-- > 0u)
    {
        const uint32_t before = requests;
        data[0]++;
        CanTx_Send(&slot, 102u, data);
        if (requests != before)
            assert(memcmp(lastData, data, 8u) == 0);   /* sai sempre a mais nova */
    }
}

int main(void)
{
    /* CAN que nunca iniciou: nem toca no hardware. */
    Send(50u);
    assert(requests == 0u && slot.state == CAN_TX_WAITING);
    CanTx_Enable();

    for (firstBox = 0u; firstBox < 3u; ++firstBox)
    {
        for (Bus bad = NO_ACK; bad <= LOCKED; ++bad)
        {
            bus = GOOD;
            Send(3u);
            assert(slot.state == CAN_TX_OK);

            /* Um envio perdido nao e falha. O resultado dele aparece no envio seguinte. */
            bus = NO_ACK;
            Send(1u);
            bus = GOOD;
            Send(3u);
            assert(slot.state == CAN_TX_OK);

            bus = bad;
            Send(CAN_TX_FAIL_LIMIT);
            assert(slot.state == CAN_TX_OK);
            Send(1u);
            assert(slot.state == CAN_TX_FAILING);
            Send(1000u);
            assert(slot.state == CAN_TX_FAILING);
        }
        bus = STUCK;                   /* o cancelamento volta a funcionar */
        Send(1u);
        bus = GOOD;
        Send(3u);
        assert(slot.state == CAN_TX_OK);
    }
    assert(aborts > 0u);
    puts("envio pela CAN: ok");
    return 0;
}
