/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    adc.h
  * @brief   This file contains all the function prototypes for
  *          the adc.c file
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __ADC_H__
#define __ADC_H__

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

extern ADC_HandleTypeDef hadc1;

/* USER CODE BEGIN Private defines */
#define ADC2_CHANNEL_COUNT  4U   /* ADC2 = sense do SW1..SW4 */
#define ADC1_CHANNEL_COUNT  9U   /* ADC1 = 7 canais do .ioc + VREFINT + temperatura */

/* Clock do ADC: PCLK2 64 MHz / 8 = 8 MHz, 144 ciclos de sampling em todos os canais.
   Tem de bater com o .ioc. Com /4 a placa dava muitos erros no ADC. */
#define ADC_PCLK2_MHZ            64UL
#define ADC_CLK_DIV              8UL
#define ADC_CONV_CYCLES          (144UL + 12UL)
#define ADC_HAL_SAMPLETIME       ADC_SAMPLETIME_144CYCLES
#define ADC_HAL_CLOCK_PRESCALER  ADC_CLOCK_SYNC_PCLK_DIV8

/* Tempo de n conversoes em us, arredondado para cima (1 conversao = ~20 us) */
#define ADC_CONVS_TIME_US(n)     ((((n) * ADC_CONV_CYCLES * ADC_CLK_DIV) + ADC_PCLK2_MHZ - 1UL) / ADC_PCLK2_MHZ)
/* USER CODE END Private defines */

void MX_ADC1_Init(void);

/* USER CODE BEGIN Prototypes */
extern ADC_HandleTypeDef hadc2;
void ADC2_UserInit(void);

/* USER CODE END Prototypes */

#ifdef __cplusplus
}
#endif

#endif /* __ADC_H__ */

