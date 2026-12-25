/*
 * pdm_config.c
 *
 * Configuracao padrao. Mensagens da Megasquirt com ID inicial 1520:
 * https://www.msextra.com/doc/pdf/Megasquirt_CAN_Broadcast.pdf
 */

#include "pdm_config.h"

enum
{
    IN_PWM1, IN_PWM2, IN_PWM3, IN_PWM4, IN_PWM5, IN_PWM6,
    IN_CANOUT_PC7, IN_CANOUT_PC6, IN_CANOUT_PB14, IN_CANOUT_PC8,
    IN_ALTERNATOR, IN_RPM, IN_COOLANT, IN_BATTERY
};

#define NO_CONDITION   { .input = CONFIG_NO_INPUT }
#define ONLY_IF(...)   { { __VA_ARGS__ }, NO_CONDITION, NO_CONDITION, NO_CONDITION }
#define BIT_ON(in)     ONLY_IF(.input = (in), .compare = COMPARE_EQUAL, .on_value = 1.0f)

PdmConfig pdmConfig =
{
    .inputs =
    {
        [IN_PWM1]        = { .id = 1553u, .type = CAN_U8,  .byte = 0u, .scale = 1.0f },
        [IN_PWM2]        = { .id = 1553u, .type = CAN_U8,  .byte = 1u, .scale = 1.0f },
        [IN_PWM3]        = { .id = 1553u, .type = CAN_U8,  .byte = 2u, .scale = 1.0f },
        [IN_PWM4]        = { .id = 1553u, .type = CAN_U8,  .byte = 3u, .scale = 1.0f },
        [IN_PWM5]        = { .id = 1553u, .type = CAN_U8,  .byte = 4u, .scale = 1.0f },
        [IN_PWM6]        = { .id = 1553u, .type = CAN_U8,  .byte = 5u, .scale = 1.0f },
        [IN_CANOUT_PC7]  = { .id = 1572u, .type = CAN_BIT, .byte = 2u, .bit = 2u, .scale = 1.0f },
        [IN_CANOUT_PC6]  = { .id = 1572u, .type = CAN_BIT, .byte = 2u, .bit = 3u, .scale = 1.0f },
        [IN_CANOUT_PB14] = { .id = 1572u, .type = CAN_BIT, .byte = 2u, .bit = 4u, .scale = 1.0f },
        [IN_CANOUT_PC8]  = { .id = 1572u, .type = CAN_BIT, .byte = 2u, .bit = 5u, .scale = 1.0f },
        [IN_ALTERNATOR]  = { .id = 1574u, .type = CAN_U8,  .byte = 5u, .scale = 1.0f },
        [IN_RPM]         = { .id = 1520u, .type = CAN_U16, .byte = 6u, .scale = 1.0f },
        /* A ECU envia decimos de grau F; aqui vira grau C. */
        [IN_COOLANT]     = { .id = 1522u, .type = CAN_S16, .byte = 6u,
                             .scale = 0.1f * 5.0f / 9.0f, .offset = -32.0f * 5.0f / 9.0f },
        [IN_BATTERY]     = { .id = 1523u, .type = CAN_S16, .byte = 2u, .scale = 0.1f },
    },
    .outputs =
    {
        [OUT_PC7]  = { .conditions = BIT_ON(IN_CANOUT_PC7), .on_duty = 100u, .duty_input = IN_PWM3,
                       .soft_start = false, .max_current = 20.0f, .retry_delay_ms = 1000u,
                       .max_retry = 15u, .max_time_overcurrent = 20u },
        [OUT_PC6]  = { .conditions = BIT_ON(IN_CANOUT_PC6), .on_duty = 100u, .duty_input = IN_PWM4,
                       .soft_start = true, .max_current = 6.0f, .retry_delay_ms = 0u,
                       .max_retry = 15u, .max_time_overcurrent = 20u },
        [OUT_PB14] = { .conditions = BIT_ON(IN_CANOUT_PB14), .on_duty = 100u, .duty_input = IN_PWM5,
                       .soft_start = true, .max_current = 20.0f, .retry_delay_ms = 1000u,
                       .max_retry = 15u, .max_time_overcurrent = 20u },
        [OUT_PC8]  = { .conditions = BIT_ON(IN_CANOUT_PC8), .on_duty = 100u, .duty_input = IN_PWM6,
                       .soft_start = true, .max_current = 10.0f, .retry_delay_ms = 1000u,
                       .max_retry = 15u, .max_time_overcurrent = 20u },
        /* Rele: so liga e desliga. */
        [OUT_ALTERNATOR] = { .conditions = ONLY_IF(.input = IN_ALTERNATOR, .compare = COMPARE_ABOVE),
                             .on_duty = 100u, .duty_input = CONFIG_NO_INPUT },
    },
    .servo_input = IN_PWM1,
    .esc_input = IN_PWM2,
};
