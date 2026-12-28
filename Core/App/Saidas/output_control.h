/*
 * output_control.h
 *
 *  Created on: Jan 26, 2026
 *      Author: diogo
 */

#ifndef APP_OUTPUT_CONTROL_H_
#define APP_OUTPUT_CONTROL_H_

#include "app_data.h"
#include "driver_cfg.h"
#include "Config/pdm_config.h"
// ===== FUNCTIONS =====

/* Chame antes do RTOS e da CAN: le a configuracao da Flash e liga as AlwaysOn que ela manda ligar. */
void Outputs_LoadConfig(void);
void OutputManager_Init(void);
void OutputTask(void *argument);

/* O que esta ligado nos pinos agora: PDM_ON_ em Can/pdm_messages.h. */
uint8_t Outputs_GetPins(void);

// Optional helpers
void Outputs_Update(void);
/* Troca a configuracao em uso. Depois da partida, so com as saidas desligadas. */
void Outputs_ApplyConfig(const PdmConfig *newConfig);

uint16_t GetOutputPWM(uint8_t ch);
bool Actuator_SelfCheck_Start(uint8_t idx);
void Actuator_SelfCheck_Service(void);

#endif /* APP_OUTPUT_CONTROL_H_ */
