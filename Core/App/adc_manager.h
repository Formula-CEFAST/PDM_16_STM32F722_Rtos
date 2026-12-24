/*
 * adc_manager.h
 *
 *  Created on: Jan 26, 2026
 *      Author: diogo
 */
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
void ADC_ProcessData(uint8_t muxState);

/* Curto ao +12 V (bit n = SWn+1), scans do ADC1 descartados e periodos do ADC2 perdidos.
   Os contadores voltam a zero depois de 65535. */
void ADC_GetDiagnostics(uint8_t *shortToVbat, uint16_t *adc1Rejected, uint16_t *adc2Overruns);

// Utility
float ADC_RawToVoltage(uint16_t raw);


#endif /* APP_ADC_MANAGER_H_ */
