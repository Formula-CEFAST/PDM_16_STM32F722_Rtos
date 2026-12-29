/*
 * adc_manager.h
 *
 *  Created on: Jan 26, 2026
 *      Author: diogo
 */
#include <stdbool.h>
#include "app_data.h"
#include "dma.h"
#include "adc.h"
#include "tim.h"

#ifndef APP_ADC_MANAGER_H_
#define APP_ADC_MANAGER_H_


// ===== RTOS SEMAPHORE (CREATED BY CUBEMX) =====

extern osSemaphoreId_t adcSemHandle;

// ===== PUBLIC FUNCTIONS =====

void ADC_Manager_Start();
void ADCTask();
void ADC_ProcessData(void);

/* O seletor pode sair da posicao 0 para ler os outros canais da SW5 e da SW6? Isso deixa SW1..SW4 sem
   leitura por 3 periodos. Uma visita ja comecada termina. */
void ADC_AllowSelector(bool allowed);

/* Curto ao +12 V (bit n = SWn+1), scans do ADC1 descartados e periodos do ADC2 perdidos.
   Os contadores voltam a zero depois de 65535. */
void ADC_GetDiagnostics(uint8_t *shortToVbat, uint16_t *adc1Rejected, uint16_t *adc2Overruns);

/* Ultimo periodo de PWM de SW1..SW4, sem o filtro de 3 periodos: mediana em contagens e quantas
   leituras valeram (0 = saida desligada, ou ligada por pouco tempo). Devolve quantos periodos
   passaram desde a partida, contando os perdidos. */
uint32_t ADC_GetSwPeriod(uint16_t value[ADC2_CHANNEL_COUNT], uint8_t samples[ADC2_CHANNEL_COUNT]);

// Utility
float ADC_RawToVoltage(uint16_t raw);


#endif /* APP_ADC_MANAGER_H_ */
