#ifndef APP_OUTPUT_LOGIC_H_
#define APP_OUTPUT_LOGIC_H_

#include "Config/pdm_config.h"

/* Chame na interrupcao da CAN, para toda mensagem recebida. */
void OutputLogic_OnFrame(uint32_t id, const uint8_t *data, uint8_t length);

/* Esquece os valores recebidos. Chame ao trocar pdmConfig. */
void OutputLogic_Reset(void);

/* false se a mensagem nunca chegou. Se a CAN parar, vale o ultimo valor. */
bool OutputLogic_GetInput(uint8_t input, float *value);

/* Como GetInput, mas arredondado e limitado a 0 a 100. */
bool OutputLogic_GetDuty(uint8_t input, uint8_t *duty);

/* Pulso de um servo ou ESC, em us, para um comando de 0 a 100. */
uint16_t OutputLogic_GetPulse(Config_ServoId servo, uint8_t percent);

/* Avalia as condicoes da saida. Sem nenhuma, so as AlwaysOn ficam ligadas. */
bool OutputLogic_IsOn(Config_OutputId output);

#endif /* APP_OUTPUT_LOGIC_H_ */
