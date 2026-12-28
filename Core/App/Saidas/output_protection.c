/*
 * output_protection.c
 *
 * Entrega a cada saida a leitura de corrente dela e guarda o estado da protecao.
 * Nao usa o HAL, para poder ser testado no PC.
 */

#include "output_protection.h"
#include <string.h>

#define PERIOD_MS        10u
#define ADC_STOPPED_MS   30u     /* sem periodo novo por esse tempo, o ADC2 parou */
#define MAX_ELAPSED_MS   1000u

/* Smart switch que mede cada saida: 0 = SW1. Igual ao adcSwCcr, em adc_manager.c. */
static const uint8_t senseOf[PROTECTED_OUTPUTS] =
{
    [OUT_PC7]  = 2u,
    [OUT_PC6]  = 1u,
    [OUT_PB14] = 3u,
    [OUT_PC8]  = 0u,
};

Overcurrent outputProtection[PROTECTED_OUTPUTS];
static Overcurrent_Config settings[PROTECTED_OUTPUTS];

static uint32_t lastPeriods;
static uint32_t lastTick;
static uint16_t elapsedMs;                 /* 0 = nada novo desde a chamada anterior */
static bool     fresh;
static uint16_t senseValue[PROTECTION_SENSES];
static uint8_t  senseSamples[PROTECTION_SENSES];

void OutputProtection_LoadConfig(const PdmConfig *config)
{
    for (uint32_t i = 0u; i < PROTECTED_OUTPUTS; ++i)
    {
        const Config_Output *output = &config->outputs[i];
        settings[i] = (Overcurrent_Config){
            .limit = PROTECTION_LIMIT,
            .start_ms = PROTECTION_START_MS,
            .trip_ms = output->max_time_overcurrent,
            .retry_delay_ms = output->retry_delay_ms,
            .max_retry = output->max_retry,
            .mode = PROTECTION_MODE,
        };
        Overcurrent_Reset(&outputProtection[i]);
    }
}

void OutputProtection_NewReadings(uint32_t periods, const uint16_t value[PROTECTION_SENSES],
                                  const uint8_t samples[PROTECTION_SENSES], uint32_t now_ms)
{
    const uint32_t newPeriods = periods - lastPeriods;
    const uint32_t sinceLast = now_ms - lastTick;
    uint32_t elapsed = 0u;

    /* O tempo vem dos periodos, e nao do relogio: a tarefa adianta e atrasa 1 ms. */
    fresh = newPeriods != 0u;
    if (fresh)
        elapsed = (newPeriods < MAX_ELAPSED_MS / PERIOD_MS) ? newPeriods * PERIOD_MS : MAX_ELAPSED_MS;
    else if (sinceLast >= ADC_STOPPED_MS)
        elapsed = (sinceLast < MAX_ELAPSED_MS) ? sinceLast : MAX_ELAPSED_MS;

    elapsedMs = (uint16_t)elapsed;
    if (elapsed == 0u)
        return;
    lastPeriods = periods;
    lastTick = now_ms;
    memcpy(senseValue, value, sizeof(senseValue));
    memcpy(senseSamples, samples, sizeof(senseSamples));
}

bool OutputProtection_Update(Config_OutputId output, bool commanded, bool readable)
{
    if (output >= PROTECTED_OUTPUTS || elapsedMs == 0u)
        return false;

    const uint8_t sense = senseOf[output];
    const Overcurrent_Input input = {
        .elapsed_ms = elapsedMs,
        .commanded = commanded,
        .measured = fresh && senseSamples[sense] > 0u,
        .readable = readable,
        .value = senseValue[sense],
    };
    const bool wasCut = OutputProtection_IsCut(output);

    Overcurrent_Step(&outputProtection[output], &settings[output], &input);
    return wasCut && !OutputProtection_IsCut(output);
}

bool OutputProtection_IsCut(Config_OutputId output)
{
    return output < PROTECTED_OUTPUTS && Overcurrent_IsCut(&outputProtection[output]);
}

bool OutputProtection_AnyCut(void)
{
    for (uint32_t i = 0u; i < PROTECTED_OUTPUTS; ++i)
    {
        if (Overcurrent_IsCut(&outputProtection[i]))
            return true;
    }
    return false;
}
