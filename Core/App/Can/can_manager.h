/*
 * can_manager.h
 *
 *  Created on: Jan 26, 2026
 *      Author: diogo
 */

#ifndef APP_CAN_MANAGER_H_
#define APP_CAN_MANAGER_H_

#include "can.h"
#include "app_data.h"
#include "cmsis_os.h"

/* Primeiro ID da Megasquirt. Os IDs que a PDM envia estao em pdm_messages.h. */
#define MEGACANID                  1520

void CAN_Manager_Init(void);

#endif /* APP_CAN_MANAGER_H_ */
