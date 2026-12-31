/*
 * servo.c
 *
 *  Created on: 5 de fev. de 2026
 *      Author: diogo
 */

#include "servo.h"
#include "output_logic.h"
#include "app_data.h"
#include "tim.h"

/* command: posicao em genericPWMDuty. 0 vem de servo_input, e 1, de esc_input (UpdateCommands).
   Os canais do mesmo timer tem sempre a mesma frequencia. */
static const struct
{
    TIM_HandleTypeDef *timer;
    uint32_t channel;
    uint8_t  command;
} outputs[SERVO_COUNT] =
{
    [SERVO_1]    = { &htim2, TIM_CHANNEL_4, 0u },     /* PB11, coletor */
    [SERVO_2]    = { &htim2, TIM_CHANNEL_3, 0u },     /* PB10, coletor */
    [SERVO_PWM1] = { &htim4, TIM_CHANNEL_4, 1u },     /* PB9 */
    [SERVO_PWM2] = { &htim4, TIM_CHANNEL_2, 1u },     /* PB7 */
    [SERVO_PWM5] = { &htim4, TIM_CHANNEL_3, 1u },     /* PB8 */
};

void Servos_Update(void)
{
    for (uint32_t i = 0u; i < SERVO_COUNT; ++i)
    {
        __HAL_TIM_SET_COMPARE(outputs[i].timer, outputs[i].channel,
                              OutputLogic_GetPulse((Config_ServoId)i, genericPWMDuty[outputs[i].command]));
    }
}

void Servo_InitConfig(void)
{
    genericPWMDuty[0] = 0u;
    genericPWMDuty[1] = 0u;
    for (uint32_t i = 0u; i < SERVO_COUNT; ++i)
        HAL_TIM_PWM_Start(outputs[i].timer, outputs[i].channel);
    Servos_Update();
}
