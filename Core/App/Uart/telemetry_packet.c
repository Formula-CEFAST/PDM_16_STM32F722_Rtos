/* Formato do pacote. Nao depende do STM32, para poder ser testado no PC. */

#include "telemetry_packet.h"

static uint8_t *Put16(uint8_t *out, uint16_t value)
{
    out[0] = (uint8_t)value;
    out[1] = (uint8_t)(value >> 8);
    return out + 2;
}

static uint8_t *PutArray16(uint8_t *out, const uint16_t *values, uint32_t count)
{
    for (uint32_t i = 0u; i < count; ++i)
        out = Put16(out, values[i]);
    return out;
}

void Telemetry_Encode(const Telemetry_Data *data, uint8_t output[TELEMETRY_PAYLOAD_SIZE])
{
    uint8_t *out = output;

    *out++ = TELEMETRY_PACKET_VERSION;
    *out++ = data->shortToVbat;
    out = Put16(out, (uint16_t)data->uptimeMs);
    out = Put16(out, (uint16_t)(data->uptimeMs >> 16));
    out = Put16(out, data->vddaMv);
    out = Put16(out, (uint16_t)data->mcuTempDeciC);
    for (uint32_t sw = 0u; sw < 4u; ++sw)
        out = PutArray16(out, data->swCurrent[sw], 2u);
    out = PutArray16(out, data->swVoltage, 4u);
    out = PutArray16(out, data->swTemp, 4u);
    out = PutArray16(out, data->sw5, 4u);
    out = PutArray16(out, data->sw6, 4u);
    out = Put16(out, data->sensorCurrent);
    out = PutArray16(out, data->spareMv, 4u);
    for (uint32_t i = 0u; i < TELEMETRY_PWM_COUNT; ++i)
        *out++ = data->pwmPercent[i];
    *out++ = data->pins;
    *out++ = data->canOut;
    for (uint32_t i = 0u; i < 8u; ++i)
        *out++ = data->canPwm[i];
    out = Put16(out, data->adc1Rejected);
    out = Put16(out, data->adc2Overruns);
    for (uint32_t i = 0u; i < TELEMETRY_PROTECTED_COUNT; ++i)
    {
        *out++ = data->protection[i].state;
        *out++ = data->protection[i].retries;
        out = Put16(out, data->protection[i].trips);
        out = Put16(out, data->protection[i].peak);
        out = Put16(out, data->protection[i].longestMs);
    }
}
