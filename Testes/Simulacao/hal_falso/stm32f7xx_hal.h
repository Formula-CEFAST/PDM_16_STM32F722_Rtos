#pragma once
/* O minimo do HAL e do FreeRTOS para compilar as saidas e o ADC2 no PC. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { uint32_t CR1, EGR, ARR, CNT, CCR1, CCR2, CCR3, CCR4; } TIM_TypeDef;
typedef struct { TIM_TypeDef *Instance; } TIM_HandleTypeDef;
typedef struct { uint32_t ODR; } GPIO_TypeDef;
typedef struct { int unused; } ADC_TypeDef;
typedef struct { ADC_TypeDef *Instance; } ADC_HandleTypeDef;
typedef enum { GPIO_PIN_RESET, GPIO_PIN_SET } GPIO_PinState;

extern TIM_TypeDef fakeTim2, fakeTim3, fakeTim4, fakeTim8, fakeTim12;
extern ADC_TypeDef fakeAdc1, fakeAdc2;
extern GPIO_TypeDef fakePorts[3];
extern uint32_t fakeTick;

#define TIM2  (&fakeTim2)
#define TIM3  (&fakeTim3)
#define TIM4  (&fakeTim4)
#define TIM8  (&fakeTim8)
#define TIM12 (&fakeTim12)
#define ADC1  (&fakeAdc1)
#define ADC2  (&fakeAdc2)
#define TIM_CR1_CEN   1u
#define TIM_EGR_UG    1u
#define TIM_CHANNEL_1 0u
#define TIM_CHANNEL_2 4u
#define TIM_CHANNEL_3 8u
#define TIM_CHANNEL_4 12u
#define FAKE_CCR(timer, channel) (*(&(timer)->Instance->CCR1 + (channel) / 4u))
#define __HAL_TIM_SET_COMPARE(timer, channel, value) (FAKE_CCR(timer, channel) = (value))
#define __HAL_TIM_GET_COMPARE(timer, channel) FAKE_CCR(timer, channel)
#define HAL_TIM_PWM_Start(timer, channel) ((void)(timer), (void)(channel))
#define HAL_ADC_Start_DMA(adc, buffer, count) ((void)(adc), (void)(buffer), (void)(count))
#define HAL_GPIO_WritePin(port, pin, state) \
    ((state) ? ((port)->ODR |= (uint32_t)(pin)) : ((port)->ODR &= ~(uint32_t)(pin)))
#define HAL_GetTick() fakeTick
#define __get_PRIMASK() 0u
#define __set_PRIMASK(value) ((void)(value))
#define __disable_irq() ((void)0)
#define GPIOA (&fakePorts[0])
#define GPIOB (&fakePorts[1])
#define GPIOC (&fakePorts[2])
#define GPIO_PIN_0  (1u << 0)
#define GPIO_PIN_1  (1u << 1)
#define GPIO_PIN_2  (1u << 2)
#define GPIO_PIN_3  (1u << 3)
#define GPIO_PIN_4  (1u << 4)
#define GPIO_PIN_5  (1u << 5)
#define GPIO_PIN_6  (1u << 6)
#define GPIO_PIN_7  (1u << 7)
#define GPIO_PIN_8  (1u << 8)
#define GPIO_PIN_9  (1u << 9)
#define GPIO_PIN_10 (1u << 10)
#define GPIO_PIN_11 (1u << 11)
#define GPIO_PIN_12 (1u << 12)
#define GPIO_PIN_13 (1u << 13)
#define GPIO_PIN_14 (1u << 14)
#define GPIO_PIN_15 (1u << 15)
