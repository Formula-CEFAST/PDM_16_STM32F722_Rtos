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
static volatile bool rearmRequest[PROTECTED_OUTPUTS];
static volatile bool clearRequest[PROTECTED_OUTPUTS];
static Overcurrent_Config settings[PROTECTED_OUTPUTS];

static uint32_t lastPeriods;
static uint32_t lastTick;
static uint16_t elapsedMs;                 /* 0 = nada novo desde a chamada anterior */
static bool     fresh;
static uint16_t senseValue[PROTECTION_SENSES];
static uint8_t  senseSamples[PROTECTION_SENSES];

/* Amperes para contagens acima do zero. Sem calibracao, 0: so o ADC no maximo conta. */
static uint16_t LimitInCounts(const Config_Output *output)
{
    if (output->amps_per_count <= 0.0f || output->max_current <= 0.0f)
        return 0u;
    const float counts = output->max_current / output->amps_per_count;
    if (counts >= (float)OVERCURRENT_ADC_FULL)
        return OVERCURRENT_ADC_FULL;       /* acima do que o ADC mede: corta com ele no maximo */
    return (counts < 1.0f) ? 1u : (uint16_t)counts;
}

void OutputProtection_LoadConfig(const PdmConfig *config)
{
    for (uint32_t i = 0u; i < PROTECTED_OUTPUTS; ++i)
    {
        const Config_Output *output = &config->outputs[i];
        settings[i] = (Overcurrent_Config){
            .zero = output->adc_zero,
            .limit = LimitInCounts(output),
            .start_ms = output->start_ms,
            .trip_ms = output->trip_ms,
            .retry_delay_ms = output->retry_delay_ms,
            .max_retry = output->max_retry,
            .mode = output->protection,        /* Config_Protection tem os valores de Overcurrent_Mode */
        };
        Overcurrent_Reset(&outputProtection[i]);
        rearmRequest[i] = false;
        clearRequest[i] = false;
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

void OutputProtection_RequestRearm(uint8_t mask)
{
    for (uint32_t i = 0u; i < PROTECTED_OUTPUTS; ++i)
    {
        if ((mask & (1u << i)) != 0u)
            rearmRequest[i] = true;
    }
}

void OutputProtection_RequestClear(uint8_t mask)
{
    for (uint32_t i = 0u; i < PROTECTED_OUTPUTS; ++i)
    {
        if ((mask & (1u << i)) != 0u)
            clearRequest[i] = true;
    }
}

bool OutputProtection_Update(Config_OutputId output, bool commanded, bool readable)
{
    if (output >= PROTECTED_OUTPUTS)
        return false;
    if (clearRequest[output])
    {
        clearRequest[output] = false;
        Overcurrent_ClearHistory(&outputProtection[output]);
    }
    if (rearmRequest[output])
    {
        const bool released = OutputProtection_IsCut(output);
        rearmRequest[output] = false;
        Overcurrent_Rearm(&outputProtection[output]);
        return released;
    }
    if (elapsedMs == 0u)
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

bool OutputProtection_CanPause(void)
{
    for (uint32_t i = 0u; i < PROTECTED_OUTPUTS; ++i)
    {
        const Overcurrent *const oc = &outputProtection[i];
        /* A rampa do soft start comeca em 0%: desligada ha pouco tempo ainda e partida. */
        const bool starting = oc->offMs < OVERCURRENT_NEW_START_MS && oc->onMs <= settings[i].start_ms;

        /* Bloqueada fica desligada ate um rearme: nao ha o que medir. */
        if (settings[i].mode == OVERCURRENT_OFF || oc->state == OVERCURRENT_BLOCKED)
            continue;
        if (oc->state != OVERCURRENT_NORMAL || starting)
            return false;
    }
    return true;
}
