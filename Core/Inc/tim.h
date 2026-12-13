/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    tim.h
  * @brief   This file contains all the function prototypes for
  *          the tim.c file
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
#ifndef __TIM_H__
#define __TIM_H__

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* USER CODE BEGIN Includes */
#include "adc.h"   /* ADC conversion time, for the ADC1 scan window below */
/* USER CODE END Includes */

extern TIM_HandleTypeDef htim2;

extern TIM_HandleTypeDef htim3;

extern TIM_HandleTypeDef htim4;

extern TIM_HandleTypeDef htim8;

extern TIM_HandleTypeDef htim10;

extern TIM_HandleTypeDef htim12;

/* USER CODE BEGIN Private defines */
/* ADC trigger: TIM3 CH4 compare (no pin) at this time into each 10 ms PWM
   period. All output PWMs (TIM3/TIM12) turn on at CNT = 0, so the ADC samples
   in the on-phase, after the MultiSense settles (VND7004: 170 us typ / 400 max). */
#define ADC_SAMPLE_DELAY_US   450u

/* PWM period of the outputs (TIM3/TIM12, 1 us tick, ARR 9999) */
#define ADC_PWM_PERIOD_US     10000u

/* ADC2 (SW1..SW4 sense) is triggered by TIM8 TRGO every ADC_SW_TRIG_PERIOD_US.
   TIM8 runs from the same 64 MHz clock / 1 us tick as TIM3 and is started
   together with it (AlignPwmTimers), so the triggers stay phase-locked to the
   PWM: they fall at ADC_SAMPLE_DELAY_US + k * ADC_SW_TRIG_PERIOD_US.
   Must divide ADC_PWM_PERIOD_US and be longer than one ADC2 scan
   (ADC_CONVS_TIME_US(4): 78 us at PCLK2/8 + 144 cycles, checked in
   adc_manager.c). */
#define ADC_SW_TRIG_PERIOD_US 250u

/* ADC1 scan length: ADC1_CHANNEL_COUNT conversions (176 us at PCLK2/8 +
   144 cycles).
   The ADC1 scan runs from ADC_SAMPLE_DELAY_US to
   ADC_SAMPLE_DELAY_US + ADC1_SCAN_US of each PWM period. */
#define ADC1_SCAN_US          ADC_CONVS_TIME_US(ADC1_CHANNEL_COUNT)

/* Guard band around the ADC1 scan: no output PWM edge (CCR) may fall in
   [ADC_SAMPLE_DELAY_US - margin, ADC_SAMPLE_DELAY_US + ADC1_SCAN_US + margin].
   A switching edge during a SAR conversion gives codes stuck at 1023/2048. */
#define ADC1_EDGE_MARGIN_US   20u
#define ADC1_WIN_START_US     (ADC_SAMPLE_DELAY_US - ADC1_EDGE_MARGIN_US)
#define ADC1_WIN_END_US       (ADC_SAMPLE_DELAY_US + ADC1_SCAN_US + ADC1_EDGE_MARGIN_US)

/* Servos (TIM2/TIM4, 20 ms, same 1 us tick) are started in AlignPwmTimers
   together with TIM3: the servo pulse rises when TIM3 CNT = SERVO_PHASE_US,
   so both servo edges (rise, and fall 600..2200 us later) stay in
   SERVO_PHASE_US .. SERVO_PHASE_US + 2200 us, away from the ADC1 scan. */
#define SERVO_PERIOD_US       20000u
#define SERVO_PHASE_US        1000u
#define SERVO_MAX_PULSE_US    2200u

/* USER CODE END Private defines */

void MX_TIM2_Init(void);
void MX_TIM3_Init(void);
void MX_TIM4_Init(void);
void MX_TIM8_Init(void);
void MX_TIM10_Init(void);
void MX_TIM12_Init(void);

void HAL_TIM_MspPostInit(TIM_HandleTypeDef *htim);

/* USER CODE BEGIN Prototypes */

/* USER CODE END Prototypes */

#ifdef __cplusplus
}
#endif

#endif /* __TIM_H__ */

