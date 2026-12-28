/* Bytes das mensagens da PDM. A tabela para a Megasquirt esta em Docs/CAN.md. */

#include "pdm_messages.h"
#include "Saidas/overcurrent.h"

static void Put16(uint8_t *out, uint16_t value)
{
    out[0] = (uint8_t)(value >> 8);
    out[1] = (uint8_t)value;
}

static Pdm_General Worst(Pdm_General a, Pdm_General b)
{
    return (a > b) ? a : b;
}

void PdmMessages_Status(const Pdm_Status *status, uint8_t data[8])
{
    Pdm_General general = (status->shortToVbat != 0u) ? PDM_WARNING : PDM_NORMAL;
    uint8_t overcurrent = 0u;

    for (uint32_t i = 0u; i < PDM_MESSAGE_OUTPUTS; ++i)
    {
        const uint8_t state = status->overcurrent[i];

        if (state == OVERCURRENT_WARNING)
        {
            overcurrent |= (uint8_t)(0x01u << i);
            general = Worst(general, PDM_WARNING);
        }
        else if (state == OVERCURRENT_CUT || state == OVERCURRENT_BLOCKED)
        {
            overcurrent |= (uint8_t)(0x10u << i);
            general = Worst(general, (state == OVERCURRENT_CUT) ? PDM_CUT : PDM_BLOCKED);
        }
    }
    if (status->stoppedTasks != 0u)
        general = PDM_TASK_STOPPED;

    data[0] = status->counter;
    data[1] = (uint8_t)general;
    data[2] = status->outputsOn;
    data[3] = overcurrent;
    data[4] = status->stoppedTasks;
    data[5] = status->shortToVbat;
    data[6] = status->major;
    data[7] = status->minor;
}

uint16_t PdmMessages_DeciAmps(float counts, uint16_t zero, float amps_per_count)
{
    const float value = (counts - (float)zero) * amps_per_count * 10.0f;

    if (!(value > 0.0f))               /* tambem pega NaN */
        return 0u;
    return (value >= 65534.5f) ? 65535u : (uint16_t)(value + 0.5f);
}

void PdmMessages_Currents(const uint16_t deciAmps[PDM_MESSAGE_OUTPUTS], uint8_t data[8])
{
    for (uint32_t i = 0u; i < PDM_MESSAGE_OUTPUTS; ++i)
    {
        Put16(&data[2u * i], deciAmps[i]);
    }
}

/* Arredonda e limita. Sem leitura (NaN) da 0. */
static int32_t Round(float value, int32_t min, int32_t max)
{
    if (value != value)
        return 0;
    if (value <= (float)min)
        return min;
    if (value >= (float)max)
        return max;
    return (int32_t)(value + ((value < 0.0f) ? -0.5f : 0.5f));
}

void PdmMessages_Board(float celsius, float volts, uint32_t uptimeMs, uint8_t data[8])
{
    const uint32_t seconds = uptimeMs / 1000u;

    Put16(&data[0], (uint16_t)(int16_t)Round(celsius * 10.0f, INT16_MIN, INT16_MAX));
    Put16(&data[2], (uint16_t)Round(volts * 1000.0f, 0, UINT16_MAX));
    Put16(&data[4], (seconds < UINT16_MAX) ? (uint16_t)seconds : UINT16_MAX);
    Put16(&data[6], 0u);
}

void PdmMessages_AlwaysOn(const uint16_t deciAmps[PDM_MESSAGE_ALWAYS_ON], uint8_t data[8])
{
    for (uint32_t i = 0u; i < PDM_MESSAGE_ALWAYS_ON; ++i)
        data[i] = (deciAmps[i] < UINT8_MAX) ? (uint8_t)deciAmps[i] : UINT8_MAX;
    Put16(&data[6], 0u);
}
