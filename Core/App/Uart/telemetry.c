/*
 * telemetry.c
 *
 * So le o estado da PDM. Nao liga nem desliga nada.
 */

#include "telemetry.h"
#include "uart_link.h"
#include "main.h"
#include "FreeRTOS.h"
#include "task.h"
#include "tim.h"
#include "app_data.h"
#include "Adc/adc_manager.h"
#include "Saidas/output_protection.h"
#include "BootProtocol/boot_protocol.h"

static bool active;
static uint32_t lastRequest;
static uint32_t nextSend;
static uint16_t sequence;

static uint16_t ToU16(float value)
{
    if (!(value > 0.0f))               /* tambem pega NaN */
        return 0u;
    return (value >= 65535.0f) ? 65535u : (uint16_t)(value + 0.5f);
}

/* O que o timer esta fazendo, e nao o que foi pedido. */
static uint8_t PwmPercent(const TIM_HandleTypeDef *timer, uint32_t channel)
{
    const uint32_t compare = __HAL_TIM_GET_COMPARE(timer, channel);
    const uint32_t period = timer->Instance->ARR + 1u;

    if (compare == 0u)
        return 0u;
    const uint32_t percent = (compare * 100u + period / 2u) / period;
    if (percent == 0u)
        return 1u;                     /* ligada, mesmo que por pouco tempo */
    return (percent > 100u) ? 100u : (uint8_t)percent;
}

static uint8_t PinBit(const GPIO_TypeDef *port, uint16_t pin, uint32_t bit)
{
    return ((port->ODR & pin) != 0u) ? (uint8_t)(1u << bit) : 0u;
}

static void Collect(Telemetry_Data *data)
{
    const ADC_Data_t *adc = &adcData;
    const float *const swCurrent[4] = {
        adc->smartswitch1_current, adc->smartswitch2_current,
        adc->smartswitch3_current, adc->smartswitch4_current,
    };
    const float swVoltage[4] = {
        adc->smartswitch1_voltage, adc->smartswitch2_voltage,
        adc->smartswitch3_voltage, adc->smartswitch4_voltage,
    };
    const float swTemp[4] = {
        adc->smartswitch1_temp, adc->smartswitch2_temp,
        adc->smartswitch3_temp, adc->smartswitch4_temp,
    };
    const float spare[4] = {
        adc->analogSpare1, adc->analogSpare2, adc->analogSpare3, adc->analogSpare4,
    };

    data->uptimeMs = HAL_GetTick();
    data->vddaMv = ToU16(adc->vref * 1000.0f);
    data->mcuTempDeciC = (int16_t)(adc->temperature * 10.0f);
    for (uint32_t i = 0u; i < 4u; ++i)
    {
        data->swCurrent[i][0] = ToU16(swCurrent[i][0]);
        data->swCurrent[i][1] = ToU16(swCurrent[i][1]);
        data->swVoltage[i] = ToU16(swVoltage[i]);
        data->swTemp[i] = ToU16(swTemp[i]);
        data->sw5[i] = ToU16(adc->smartswitch5[i]);
        data->sw6[i] = ToU16(adc->smartswitch6[i]);
        data->spareMv[i] = ToU16(spare[i] * 1000.0f);
    }
    data->sensorCurrent = ToU16(adc->sensorCurrent);

    data->pwmPercent[0] = PwmPercent(&htim12, TIM_CHANNEL_1);   /* PB14 */
    data->pwmPercent[1] = PwmPercent(&htim12, TIM_CHANNEL_2);   /* PB15 */
    data->pwmPercent[2] = PwmPercent(&htim3, TIM_CHANNEL_1);    /* PC6 */
    data->pwmPercent[3] = PwmPercent(&htim3, TIM_CHANNEL_2);    /* PC7 */
    data->pwmPercent[4] = PwmPercent(&htim3, TIM_CHANNEL_3);    /* PC8 */

    data->pins = PinBit(BUCK_2_GPIO_Port, BUCK_2_Pin, 0u)
               | PinBit(Alternator_Relay_GPIO_Port, Alternator_Relay_Pin, 1u)
               | PinBit(AlwaysOnA8_GPIO_Port, AlwaysOnA8_Pin, 2u)
               | PinBit(AlwaysOnA9_GPIO_Port, AlwaysOnA9_Pin, 3u)
               | PinBit(AlwaysOnA10_GPIO_Port, AlwaysOnA10_Pin, 4u)
               | PinBit(AlwaysOn_GPIO_Port, AlwaysOn_Pin, 5u)
               | PinBit(AlwaysOnC11_GPIO_Port, AlwaysOnC11_Pin, 6u)
               | PinBit(AlwaysOnC9_GPIO_Port, AlwaysOnC9_Pin, 7u);

    data->canOut = 0u;
    for (uint32_t i = 0u; i < 8u; ++i)
    {
        if (canOutStatus[i] != 0u)
            data->canOut |= (uint8_t)(1u << i);
        data->canPwm[i] = genericPWMDuty[i];
    }

    _Static_assert(TELEMETRY_PROTECTED_COUNT == PROTECTED_OUTPUTS, "PC7 a PC8");
    for (uint32_t i = 0u; i < PROTECTED_OUTPUTS; ++i)
    {
        const Overcurrent *const oc = &outputProtection[i];
        data->protection[i] = (Telemetry_Protection){
            .state = (uint8_t)(oc->state | (oc->noReading ? TELEMETRY_NO_READING : 0u)),
            .retries = oc->retries, .trips = oc->trips, .peak = oc->peak, .longestMs = oc->longestMs,
        };
    }

    ADC_GetDiagnostics(&data->shortToVbat, &data->adc1Rejected, &data->adc2Overruns);
}

void Telemetry_OnRequest(void)
{
    lastRequest = HAL_GetTick();
    if (!active)
    {
        active = true;
        nextSend = lastRequest;        /* o primeiro pacote sai na hora */
    }
}

void Telemetry_Stop(void)
{
    active = false;
}

uint32_t Telemetry_Service(void)
{
    const uint32_t now = HAL_GetTick();

    if (active && (now - lastRequest) >= TELEMETRY_TIMEOUT_MS)
        active = false;
    if (!active)
        return portMAX_DELAY;

    if ((int32_t)(now - nextSend) >= 0)
    {
        if (UartLink_IsBusy())
            return 1u;                 /* outra resposta esta saindo: tenta no proximo tick */

        Telemetry_Data data;
        uint8_t payload[TELEMETRY_PAYLOAD_SIZE];

        Collect(&data);
        Telemetry_Encode(&data, payload);
        (void)UartLink_Send(TELEMETRY_COMMAND | BOOT_PROTOCOL_RESPONSE_FLAG, sequence++,
                            payload, sizeof(payload));
        nextSend += TELEMETRY_PERIOD_MS;
        if ((int32_t)(now - nextSend) >= 0)
            nextSend = now + TELEMETRY_PERIOD_MS;   /* atrasou: nao manda em rajada */
    }
    return pdMS_TO_TICKS(nextSend - now);
}
