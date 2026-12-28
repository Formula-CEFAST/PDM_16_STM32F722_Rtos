/* Bytes das mensagens da PDM. A tabela para a Megasquirt esta em Docs/CAN.md. */

#include "pdm_messages.h"
#include "Saidas/overcurrent.h"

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
        data[2u * i] = (uint8_t)(deciAmps[i] >> 8);
        data[2u * i + 1u] = (uint8_t)deciAmps[i];
    }
}
