/*
 * pdm_config.c
 *
 * Configuracao padrao. Mensagens da Megasquirt com ID inicial 1520:
 * https://www.msextra.com/doc/pdf/Megasquirt_CAN_Broadcast.pdf
 */

#include "pdm_config.h"
#include <math.h>
#include <stddef.h>
#include <string.h>

enum
{
    IN_PWM1, IN_PWM2, IN_PWM3, IN_PWM4, IN_PWM5, IN_PWM6,
    IN_CANOUT_PC7, IN_CANOUT_PC6, IN_CANOUT_PB14, IN_CANOUT_PC8,
    IN_ALTERNATOR, IN_RPM, IN_COOLANT, IN_BATTERY
};

#define NO_CONDITION   { .input = CONFIG_NO_INPUT }
#define ONLY_IF(...)   { { __VA_ARGS__ }, NO_CONDITION, NO_CONDITION, NO_CONDITION }
#define ALWAYS_ON(label) { .name = (label), .conditions = { NO_CONDITION, NO_CONDITION, NO_CONDITION, \
                           NO_CONDITION }, .on_duty = 100u, .duty_input = CONFIG_NO_INPUT }
/* Usado tambem para completar uma configuracao antiga. Servos invertidos: 0% e o pulso maior. */
#define SERVO_DEFAULT_PERIOD_MS 20u
#define SERVO_DEFAULTS                      \
    {                                       \
        [SERVO_1]    = { 2120u, 1400u },    \
        [SERVO_2]    = { 2120u, 1400u },    \
        [SERVO_PWM1] = { 1000u, 2000u },    \
        [SERVO_PWM2] = { 1000u, 2000u },    \
        [SERVO_PWM5] = { 1000u, 2000u },    \
    }
#define BIT_ON(in)     ONLY_IF(.input = (in), .compare = COMPARE_EQUAL, .on_value = 1.0f)

PdmConfig pdmConfig =
{
    .inputs =
    {
        [IN_PWM1]        = { .name = "Generic PWM 1 (servos)",
                             .id = 1553u, .type = CAN_U8,  .byte = 0u, .scale = 1.0f },
        [IN_PWM2]        = { .name = "Generic PWM 2 (ESC)",
                             .id = 1553u, .type = CAN_U8,  .byte = 1u, .scale = 1.0f },
        [IN_PWM3]        = { .name = "Generic PWM 3",
                             .id = 1553u, .type = CAN_U8,  .byte = 2u, .scale = 1.0f },
        [IN_PWM4]        = { .name = "Generic PWM 4",
                             .id = 1553u, .type = CAN_U8,  .byte = 3u, .scale = 1.0f },
        [IN_PWM5]        = { .name = "Generic PWM 5",
                             .id = 1553u, .type = CAN_U8,  .byte = 4u, .scale = 1.0f },
        [IN_PWM6]        = { .name = "Generic PWM 6",
                             .id = 1553u, .type = CAN_U8,  .byte = 5u, .scale = 1.0f },
        [IN_CANOUT_PC7]  = { .name = "CAN output, bit 2",
                             .id = 1572u, .type = CAN_BIT, .byte = 2u, .bit = 2u, .scale = 1.0f },
        [IN_CANOUT_PC6]  = { .name = "CAN output, bit 3",
                             .id = 1572u, .type = CAN_BIT, .byte = 2u, .bit = 3u, .scale = 1.0f },
        [IN_CANOUT_PB14] = { .name = "CAN output, bit 4",
                             .id = 1572u, .type = CAN_BIT, .byte = 2u, .bit = 4u, .scale = 1.0f },
        [IN_CANOUT_PC8]  = { .name = "CAN output, bit 5",
                             .id = 1572u, .type = CAN_BIT, .byte = 2u, .bit = 5u, .scale = 1.0f },
        [IN_ALTERNATOR]  = { .name = "Duty do alternador",
                             .id = 1574u, .type = CAN_U8,  .byte = 5u, .scale = 1.0f },
        [IN_RPM]         = { .name = "Rotação",
                             .id = 1520u, .type = CAN_U16, .byte = 6u, .scale = 1.0f },
        /* A ECU envia decimos de grau F; aqui vira grau C. */
        [IN_COOLANT]     = { .name = "Temperatura da água",
                             .id = 1522u, .type = CAN_S16, .byte = 6u,
                             .scale = 0.1f * 5.0f / 9.0f, .offset = -32.0f * 5.0f / 9.0f },
        [IN_BATTERY]     = { .name = "Tensão da bateria",
                             .id = 1523u, .type = CAN_S16, .byte = 2u, .scale = 0.1f },
    },
    .outputs =
    {
        [OUT_PC7]  = { .name = "HighCurrent_1",
                             .conditions = BIT_ON(IN_CANOUT_PC7), .on_duty = 100u, .duty_input = IN_PWM3,
                       .soft_start = false, .max_current = 20.0f, .retry_delay_ms = 1000u,
                       .start_ms = 500u, .trip_ms = 100u, .max_retry = 3u, .protection = PROTECTION_WARN },
        /* start_ms com soft start: a rampa dura 1 s e a corrente fica alta ate o fim dela.
           Bomba de combustivel: corta e tenta de novo para sempre. */
        [OUT_PC6]  = { .name = "MediumCurrent_2",
                             .conditions = BIT_ON(IN_CANOUT_PC6), .on_duty = 100u, .duty_input = IN_PWM4,
                       .soft_start = true, .max_current = 6.0f, .retry_delay_ms = 1000u,
                       .start_ms = 1500u, .trip_ms = 100u, .max_retry = 255u, .protection = PROTECTION_WARN },
        [OUT_PB14] = { .name = "BUCK_1",
                             .conditions = BIT_ON(IN_CANOUT_PB14), .on_duty = 100u, .duty_input = IN_PWM5,
                       .soft_start = true, .max_current = 20.0f, .retry_delay_ms = 1000u,
                       .start_ms = 1500u, .trip_ms = 100u, .max_retry = 3u, .protection = PROTECTION_WARN },
        [OUT_PC8]  = { .name = "HighCurrent_2",
                             .conditions = BIT_ON(IN_CANOUT_PC8), .on_duty = 100u, .duty_input = IN_PWM6,
                       .soft_start = true, .max_current = 10.0f, .retry_delay_ms = 1000u,
                       .start_ms = 1500u, .trip_ms = 100u, .max_retry = 3u, .protection = PROTECTION_WARN },
        /* Rele: so liga e desliga. */
        [OUT_ALTERNATOR] = { .name = "Relé do alternador",
                             .conditions = ONLY_IF(.input = IN_ALTERNATOR, .compare = COMPARE_ABOVE),
                             .on_duty = 100u, .duty_input = CONFIG_NO_INPUT },
        [OUT_ON_B13] = ALWAYS_ON("AlwaysOnB13"),
        [OUT_ON_A8]  = ALWAYS_ON("AlwaysOnA8"),
        [OUT_ON_A9]  = ALWAYS_ON("AlwaysOnA9"),
        [OUT_ON_A10] = ALWAYS_ON("AlwaysOnA10"),
        [OUT_ON_C11] = ALWAYS_ON("AlwaysOnC11"),
        [OUT_ON_C9]  = ALWAYS_ON("AlwaysOnC9"),
    },
    .servo_input = IN_PWM1,
    .esc_input = IN_PWM2,
    .servo_period_ms = SERVO_DEFAULT_PERIOD_MS,
    .esc_period_ms = SERVO_DEFAULT_PERIOD_MS,
    .servos = SERVO_DEFAULTS,
};

static void SetDefaultServos(PdmConfig *config)
{
    static const Config_Servo servos[SERVO_COUNT] = SERVO_DEFAULTS;

    config->servo_period_ms = SERVO_DEFAULT_PERIOD_MS;
    config->esc_period_ms = SERVO_DEFAULT_PERIOD_MS;
    memcpy(config->servos, servos, sizeof(servos));
}

void PdmConfig_FromV4(const uint8_t old[CONFIG_V4_SIZE], PdmConfig *config)
{
    _Static_assert(offsetof(PdmConfig, servos) == CONFIG_V4_SIZE, "a versao 4 acaba onde os pulsos comecam");

    memcpy(config, old, CONFIG_V4_SIZE);
    SetDefaultServos(config);
}

void PdmConfig_FromV3(const uint8_t old[CONFIG_V3_SIZE], PdmConfig *config)
{
    static const Config_Output alwaysOnC9 = ALWAYS_ON("AlwaysOnC9");
    const size_t before = offsetof(PdmConfig, outputs[OUT_ON_C9]);

    memcpy(config, old, before);
    config->outputs[OUT_ON_C9] = alwaysOnC9;
    memcpy(&config->servo_input, &old[before], CONFIG_V3_SIZE - before);
    SetDefaultServos(config);
}

static bool InputExists(const PdmConfig *config, uint8_t input)
{
    return input < CONFIG_MAX_INPUTS && config->inputs[input].type != CAN_UNUSED;
}

static bool InputIsValid(const Config_CanInput *input)
{
    if (input->type == CAN_UNUSED)
        return true;
    const uint32_t size = (input->type == CAN_U16 || input->type == CAN_S16) ? 2u : 1u;
    const uint32_t maxId = ((input->id & CONFIG_EXTENDED_ID) != 0u) ? 0x1FFFFFFFu : 0x7FFu;

    return input->type <= CAN_S16 && (input->id & ~CONFIG_EXTENDED_ID) <= maxId &&
           input->byte + size <= 8u && input->bit < 8u &&
           isfinite(input->scale) && input->scale != 0.0f && isfinite(input->offset);
}

static bool ConditionIsValid(const PdmConfig *config, const Config_Condition *condition)
{
    if (condition->input == CONFIG_NO_INPUT)
        return true;
    if (!InputExists(config, condition->input) || condition->compare > COMPARE_DIFFERENT ||
        !isfinite(condition->on_value) || !isfinite(condition->off_value))
        return false;
    if (condition->compare == COMPARE_ABOVE)
        return condition->off_value <= condition->on_value;
    if (condition->compare == COMPARE_BELOW)
        return condition->off_value >= condition->on_value;
    return true;
}

static bool ProtectionIsValid(const Config_Output *output, uint32_t index)
{
    if (!isfinite(output->max_current) || output->max_current < 0.0f ||
        !isfinite(output->amps_per_count) || output->amps_per_count < 0.0f ||
        output->adc_zero > 4095u || output->protection > PROTECTION_PROTECT)
        return false;
    if (index >= CONFIG_PROTECTED_OUTPUTS)
        return output->protection == PROTECTION_OFF;
    return output->protection != PROTECTION_PROTECT ||
           (output->max_current > 0.0f && output->amps_per_count > 0.0f);
}

static bool OutputIsValid(const PdmConfig *config, uint32_t index)
{
    const Config_Output *output = &config->outputs[index];

    for (uint32_t i = 0u; i < CONFIG_MAX_CONDITIONS; ++i)
    {
        if (!ConditionIsValid(config, &output->conditions[i]))
            return false;
    }
    /* O rele e as AlwaysOn so ligam e desligam. */
    const bool dutyOk = output->duty_input == CONFIG_NO_INPUT ||
                        (index < OUT_ALTERNATOR && InputExists(config, output->duty_input));
    return dutyOk && output->any <= 1u && output->soft_start <= 1u && output->on_duty <= 100u &&
           ProtectionIsValid(output, index);
}

static bool PulseIsValid(uint16_t us)
{
    return us >= CONFIG_PULSE_MIN_US && us <= CONFIG_PULSE_MAX_US;
}

/* So divisores que mantem as bordas dos pulsos fora da leitura do ADC1 (output_control.c). */
static bool PeriodIsValid(uint8_t ms)
{
    return ms == 20u || ms == 10u || ms == 5u;
}

static bool ServosAreValid(const PdmConfig *config)
{
    for (uint32_t i = 0u; i < SERVO_COUNT; ++i)
    {
        if (!PulseIsValid(config->servos[i].pulse_0_us) || !PulseIsValid(config->servos[i].pulse_100_us))
            return false;
    }
    return PeriodIsValid(config->servo_period_ms) && PeriodIsValid(config->esc_period_ms) &&
           (config->servo_input == CONFIG_NO_INPUT || InputExists(config, config->servo_input)) &&
           (config->esc_input == CONFIG_NO_INPUT || InputExists(config, config->esc_input));
}

uint8_t PdmConfig_Check(const PdmConfig *config)
{
    for (uint32_t i = 0u; i < CONFIG_MAX_INPUTS; ++i)
    {
        if (!InputIsValid(&config->inputs[i]))
            return (uint8_t)(CONFIG_CHECK_INPUT + i);
    }
    for (uint32_t i = 0u; i < OUT_COUNT; ++i)
    {
        if (!OutputIsValid(config, i))
            return (uint8_t)(CONFIG_CHECK_OUTPUT + i);
    }
    return ServosAreValid(config) ? CONFIG_CHECK_OK : CONFIG_CHECK_SERVO;
}
