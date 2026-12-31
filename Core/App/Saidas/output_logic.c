/*
 * output_logic.c
 *
 * Le da CAN os valores escolhidos em pdmConfig e decide quando cada saida liga.
 * Nao usa o HAL, para poder ser testado no PC.
 */

#include "output_logic.h"
#include <math.h>
#include <string.h>

static volatile int32_t rawValue[CONFIG_MAX_INPUTS];
static volatile bool received[CONFIG_MAX_INPUTS];
static bool conditionOn[OUT_COUNT][CONFIG_MAX_CONDITIONS];

void OutputLogic_OnFrame(uint32_t id, const uint8_t *data, uint8_t length)
{
    for (uint32_t i = 0u; i < CONFIG_MAX_INPUTS; ++i)
    {
        const Config_CanInput *input = &pdmConfig.inputs[i];
        const uint32_t size = (input->type == CAN_U16 || input->type == CAN_S16) ? 2u : 1u;

        if (input->type == CAN_UNUSED || input->id != id || input->byte + size > length)
            continue;

        const uint8_t *p = &data[input->byte];
        switch (input->type)
        {
        case CAN_BIT: rawValue[i] = (p[0] >> input->bit) & 1;              break;
        case CAN_U8:  rawValue[i] = p[0];                                  break;
        case CAN_S8:  rawValue[i] = (int8_t)p[0];                          break;
        case CAN_U16: rawValue[i] = (uint16_t)((p[0] << 8) | p[1]);        break;
        case CAN_S16: rawValue[i] = (int16_t)((p[0] << 8) | p[1]);         break;
        default:      continue;
        }
        received[i] = true;
    }
}

void OutputLogic_Reset(void)
{
    for (uint32_t i = 0u; i < CONFIG_MAX_INPUTS; ++i)
        received[i] = false;
    memset(conditionOn, 0, sizeof(conditionOn));
}

bool OutputLogic_GetInput(uint8_t input, float *value)
{
    if (input >= CONFIG_MAX_INPUTS || !received[input])
        return false;
    *value = (float)rawValue[input] * pdmConfig.inputs[input].scale + pdmConfig.inputs[input].offset;
    return true;
}

bool OutputLogic_GetDuty(uint8_t input, uint8_t *duty)
{
    float value;
    if (!OutputLogic_GetInput(input, &value))
        return false;
    *duty = (value <= 0.0f) ? 0u : (value >= 100.0f) ? 100u : (uint8_t)(value + 0.5f);
    return true;
}

uint16_t OutputLogic_GetPulse(Config_ServoId servo, uint8_t percent)
{
    const int32_t from = pdmConfig.servos[servo].pulse_0_us;
    const int32_t to = pdmConfig.servos[servo].pulse_100_us;

    if (percent > 100u)
        percent = 100u;
    return (uint16_t)(from + (to - from) * (int32_t)percent / 100);
}

static bool Evaluate(const Config_Condition *condition, bool wasOn)
{
    float value;
    if (!OutputLogic_GetInput(condition->input, &value))
        return false;

    /* Igual: ate meio passo do valor lido, por causa do arredondamento da escala. */
    const bool equal = fabsf(value - condition->on_value) <
                       0.5f * fabsf(pdmConfig.inputs[condition->input].scale);
    switch (condition->compare)
    {
    case COMPARE_ABOVE:     return value > condition->on_value || (wasOn && value > condition->off_value);
    case COMPARE_BELOW:     return value < condition->on_value || (wasOn && value < condition->off_value);
    case COMPARE_EQUAL:     return equal;
    case COMPARE_DIFFERENT: return !equal;
    default:                return false;
    }
}

bool OutputLogic_IsOn(Config_OutputId output)
{
    const Config_Output *config = &pdmConfig.outputs[output];
    uint32_t used = 0u;
    uint32_t on = 0u;

    /* Avalia todas, mesmo que uma ja decida: cada uma guarda o proprio estado. */
    for (uint32_t i = 0u; i < CONFIG_MAX_CONDITIONS; ++i)
    {
        if (config->conditions[i].input == CONFIG_NO_INPUT)
            continue;
        conditionOn[output][i] = Evaluate(&config->conditions[i], conditionOn[output][i]);
        used++;
        if (conditionOn[output][i])
            on++;
    }
    if (used == 0u)
        return output >= OUT_FIRST_ALWAYS_ON;
    return config->any ? on > 0u : on == used;
}
