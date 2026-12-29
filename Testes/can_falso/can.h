/* O minimo da CAN para testar no PC. Quem usa define as funcoes. */
#ifndef CAN_FALSO_H_
#define CAN_FALSO_H_

#include <stdint.h>

typedef struct { volatile uint32_t MCR, BTR, ESR, TSR; } CAN_TypeDef;
typedef struct { CAN_TypeDef *Instance; } CAN_HandleTypeDef;
typedef struct { uint32_t StdId, ExtId, IDE, RTR, DLC; int TransmitGlobalTime; } CAN_TxHeaderTypeDef;
typedef struct { uint32_t StdId, ExtId, IDE, RTR, DLC; } CAN_RxHeaderTypeDef;
typedef struct
{
    uint32_t FilterBank, FilterMode, FilterScale, FilterIdHigh, FilterIdLow, FilterMaskIdHigh,
             FilterMaskIdLow, FilterFIFOAssignment, FilterActivation, SlaveStartFilterBank;
} CAN_FilterTypeDef;
#ifdef CAN_FALSO_COM_HAL
#include "main.h"
#endif
typedef enum { HAL_OK = 0, HAL_ERROR } HAL_StatusTypeDef;

#define DISABLE 0
#define ENABLE  1
#define CAN_ID_EXT 4u
#define CAN_FILTERMODE_IDMASK 0u
#define CAN_FILTERSCALE_32BIT 1u
#define CAN_RX_FIFO0 0u
#define CAN_IT_RX_FIFO0_MSG_PENDING 2u
#define CAN_ID_STD 0u
#define CAN_RTR_DATA 0u
#define CAN_TX_MAILBOX0 1u
#define CAN_TX_MAILBOX1 2u
#define CAN_TX_MAILBOX2 4u
#define CAN_TSR_TXOK0 (1u << 1)        /* posicoes do manual do STM32F7 */
#define CAN_TSR_TXOK1 (1u << 9)
#define CAN_TSR_TXOK2 (1u << 17)

extern CAN_HandleTypeDef hcan1;
HAL_StatusTypeDef HAL_CAN_ConfigFilter(CAN_HandleTypeDef *hcan, const CAN_FilterTypeDef *filter);
void CAN_UseTestRx(void);
HAL_StatusTypeDef HAL_CAN_Start(CAN_HandleTypeDef *hcan);
HAL_StatusTypeDef HAL_CAN_Init(CAN_HandleTypeDef *hcan);
HAL_StatusTypeDef HAL_CAN_ActivateNotification(CAN_HandleTypeDef *hcan, uint32_t interrupts);
HAL_StatusTypeDef HAL_CAN_GetRxMessage(CAN_HandleTypeDef *hcan, uint32_t fifo, CAN_RxHeaderTypeDef *header,
                                       uint8_t data[]);
uint32_t HAL_CAN_IsTxMessagePending(const CAN_HandleTypeDef *hcan, uint32_t mailboxes);
HAL_StatusTypeDef HAL_CAN_AbortTxRequest(CAN_HandleTypeDef *hcan, uint32_t mailboxes);
HAL_StatusTypeDef HAL_CAN_AddTxMessage(CAN_HandleTypeDef *hcan, const CAN_TxHeaderTypeDef *header,
                                       const uint8_t data[], uint32_t *mailbox);

#endif /* CAN_FALSO_H_ */
