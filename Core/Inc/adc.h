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
#define ADC2_CHANNEL_COUNT  4U   /* ADC2 = SW1..SW4 MultiSense (adc.c user code) */

/* ===== ADC clock (single source of truth for all ADC timing) =====
 * The ADC prescaler (ADC_CCR.ADCPRE) is shared by ADC1/2/3: the value used is
 * the one written by the LAST HAL_ADC_Init. It must be the same in the .ioc
 * (ADC1 -> MX_ADC1_Init) and in ADC2_UserInit; ADC2_UserInit checks it.
 * At PCLK2/4 (16 MHz) this board gives SAR errors (codes stuck at 0x1FF,
 * 0x3FF, 0x800 ... also on VREFINT) in 13..96 % of the scans: VDDA (= VREF+
 * on LQFP64) does not recover between bit decisions. /6 still 0..4 %.
 * /8 (8 MHz) with 144-cycle sampling is the setting in use.
 * The sampling time must also match the .ioc (ADC1 channels, all ranks);
 * ADC2_UserInit checks it too. 144 cycles at 8 MHz = 18 us, above the 10 us
 * the VREFINT and the temperature sensor need. */
#define ADC_PCLK2_HZ          64000000UL   /* checked at run time in ADC2_UserInit */
#define ADC_CLK_DIV           8U           /* 4, 6 or 8 */
#define ADC_SAMPLE_CYCLES     144U         /* all channels, ADC1 (.ioc) and ADC2 */
#define ADC_CONV_CYCLES       (ADC_SAMPLE_CYCLES + 12U)

#if   (ADC_SAMPLE_CYCLES == 144U)
#define ADC_HAL_SAMPLETIME       ADC_SAMPLETIME_144CYCLES
#elif (ADC_SAMPLE_CYCLES == 480U)
#define ADC_HAL_SAMPLETIME       ADC_SAMPLETIME_480CYCLES
#else
#error "ADC_SAMPLE_CYCLES must be 144 or 480 (add the mapping)"
#endif

#if   (ADC_CLK_DIV == 4U)
#define ADC_HAL_CLOCK_PRESCALER  ADC_CLOCK_SYNC_PCLK_DIV4
#elif (ADC_CLK_DIV == 6U)
#define ADC_HAL_CLOCK_PRESCALER  ADC_CLOCK_SYNC_PCLK_DIV6
#elif (ADC_CLK_DIV == 8U)
#define ADC_HAL_CLOCK_PRESCALER  ADC_CLOCK_SYNC_PCLK_DIV8
#else
#error "ADC_CLK_DIV must be 4, 6 or 8"
#endif

/* Time of n conversions in us, rounded up:
   n * ADC_CONV_CYCLES * ADC_CLK_DIV / PCLK2 (in MHz) */
#define ADC_PCLK2_MHZ            (ADC_PCLK2_HZ / 1000000UL)
#define ADC_CONVS_TIME_US(n)     ((((n) * ADC_CONV_CYCLES * ADC_CLK_DIV) + ADC_PCLK2_MHZ - 1UL) / ADC_PCLK2_MHZ)

/* ADC1 scan: 7 external channels (.ioc) + VREFINT + MCU temp (adc.c user code) */
#define ADC1_CHANNEL_COUNT       9U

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

