/*
 * can_manager.c
 *
 *  Created on: Jan 26, 2026
 *      Author: diogo
 */


#include "can_manager.h"
#include "can_monitor.h"
#include "can_tx.h"
#include "Saidas/output_logic.h"
#include "Uart/can_test.h"
// ===== External FDCAN handle from CubeMX =====

extern CAN_HandleTypeDef hcan1;
CAN_RxHeaderTypeDef rxHeader;
uint8_t rxData[8];

// ================= INIT =================

void CAN_Manager_Init(void)
{
	  CAN_FilterTypeDef  sFilterConfig;

	      	sFilterConfig.FilterBank = 10;
	        sFilterConfig.FilterMode = CAN_FILTERMODE_IDMASK;
	        sFilterConfig.FilterScale = CAN_FILTERSCALE_32BIT;
	        sFilterConfig.FilterIdHigh = 0x0000;
	        sFilterConfig.FilterIdLow = 0x0000;
	        sFilterConfig.FilterMaskIdHigh = 0x0000;
	        sFilterConfig.FilterMaskIdLow = 0x0000;
	        sFilterConfig.FilterFIFOAssignment = CAN_RX_FIFO0;
	        sFilterConfig.FilterActivation = ENABLE;
	        sFilterConfig.SlaveStartFilterBank = 0;

	        if(HAL_CAN_ConfigFilter(&hcan1, &sFilterConfig) != HAL_OK)
	        {
	          /* Filter configuration Error */
	          Error_Handler();
	        }
#ifdef PDM_CAN_LOOPBACK
	  CAN_UseTestRx();
#endif
	  /* O HAL desiste apos 10 ms se o barramento nao estiver livre. Sem repetir, a PDM
	     ficaria sem CAN ate o proximo reset. Os filtros continuam configurados. */
	  while (HAL_CAN_Start(&hcan1) != HAL_OK)
	  {
	    osDelay(100);
	    HAL_CAN_Init(&hcan1);
	  }
	 HAL_CAN_ActivateNotification(&hcan1, CAN_IT_RX_FIFO0_MSG_PENDING);
	 CanTx_Enable();

}

void HAL_CAN_RxFifo0MsgPendingCallback(CAN_HandleTypeDef *hcan) {

	if (HAL_CAN_GetRxMessage(hcan, CAN_RX_FIFO0, &rxHeader, rxData) != HAL_OK)
		return;

	const uint32_t id = (rxHeader.IDE == CAN_ID_EXT) ? (rxHeader.ExtId | CONFIG_EXTENDED_ID)
	                                                 : rxHeader.StdId;

	CanMonitor_OnFrame(&rxHeader, rxData);
#ifdef PDM_CAN_LOOPBACK
	CanTest_OnFrame(id, rxData);
#endif
	if (rxHeader.RTR == CAN_RTR_DATA)
		OutputLogic_OnFrame(id, rxData, (uint8_t)rxHeader.DLC);

	if (id == MEGACANID + 3)
		tensaoBatMega = (uint16_t)rxData[3];
}
