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
#include "adc.h"   /* tempo de conversao do ADC */
/* USER CODE END Includes */

extern TIM_HandleTypeDef htim2;

extern TIM_HandleTypeDef htim3;

extern TIM_HandleTypeDef htim4;

extern TIM_HandleTypeDef htim8;

extern TIM_HandleTypeDef htim10;

extern TIM_HandleTypeDef htim12;

/* USER CODE BEGIN Private defines */
/* Tempos dentro do periodo de PWM das saidas (10 ms, tick de 1 us).
   Todas as saidas ligam em CNT = 0. */
#define ADC_PWM_PERIOD_US     10000u
#define ADC_SAMPLE_DELAY_US   450u    /* ADC1 dispara aqui, depois do sense assentar */
#define ADC_SW_TRIG_PERIOD_US 250u    /* ADC2 (SW1..SW4) dispara a cada 250 us */

/* Janela do scan do ADC1: nenhuma saida pode desligar dentro dela (+-20 us),
   senao o ADC le valores errados (1023/2048). */
#define ADC1_SCAN_US          ADC_CONVS_TIME_US(ADC1_CHANNEL_COUNT)
#define ADC1_EDGE_MARGIN_US   20u
#define ADC1_WIN_START_US     (ADC_SAMPLE_DELAY_US - ADC1_EDGE_MARGIN_US)
#define ADC1_WIN_END_US       (ADC_SAMPLE_DELAY_US + ADC1_SCAN_US + ADC1_EDGE_MARGIN_US)

/* Servos: o pulso comeca 1000 us depois das saidas, longe do scan do ADC1. O periodo vem da
   configuracao: 20, 10 ou 5 ms. */
#define SERVO_PHASE_US        1000u
#define SERVO_MIN_PERIOD_US   5000u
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

