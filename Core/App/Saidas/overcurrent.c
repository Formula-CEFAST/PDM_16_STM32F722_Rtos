/*
 * overcurrent.c
 *
 * Decide quando cortar uma saida por sobrecorrente, quando tentar de novo e quando bloquear.
 * Nao usa o HAL, para poder ser testado no PC.
 */

#include "overcurrent.h"
#include <string.h>

/* Soma sem dar a volta: uma saida pode ficar ligada por semanas. */
static void AddTime(uint32_t *counter, uint16_t elapsed)
{
    if (*counter <= UINT32_MAX - elapsed)
        *counter += elapsed;
}

/* A saida vai (re)ligar: o tempo de partida comeca de novo. */
static void Restart(Overcurrent *oc)
{
    oc->state = OVERCURRENT_NORMAL;
    oc->onMs = 0u;
    oc->overMs = 0u;
    oc->aboveMs = 0u;
    oc->waitMs = 0u;
    oc->goodMs = 0u;
    oc->noReadingMs = 0u;
    oc->noReading = false;
}

void Overcurrent_Reset(Overcurrent *oc)
{
    memset(oc, 0, sizeof(*oc));
}

void Overcurrent_Rearm(Overcurrent *oc)
{
    Restart(oc);
    oc->retries = 0u;
}

void Overcurrent_ClearHistory(Overcurrent *oc)
{
    oc->trips = 0u;
    oc->peak = 0u;
    oc->longestMs = 0u;
}

bool Overcurrent_IsCut(const Overcurrent *oc)
{
    return oc->state == OVERCURRENT_CUT || oc->state == OVERCURRENT_BLOCKED;
}

static void Trip(Overcurrent *oc, const Overcurrent_Config *config)
{
    if (oc->trips < UINT16_MAX)
        oc->trips++;
    oc->overMs = 0u;
    oc->waitMs = 0u;

    if (config->mode == OVERCURRENT_WARN)
        oc->state = OVERCURRENT_WARNING;
    else if (config->max_retry == OVERCURRENT_RETRY_FOREVER || oc->retries < config->max_retry)
        oc->state = OVERCURRENT_CUT;
    else
        oc->state = OVERCURRENT_BLOCKED;
}

/* Saida ligada e com leitura neste periodo. */
static void CheckCurrent(Overcurrent *oc, const Overcurrent_Config *config, const Overcurrent_Input *input)
{
    const uint32_t value = (input->value > config->zero) ? (uint32_t)input->value - config->zero : 0u;
    const bool full = input->value >= OVERCURRENT_ADC_FULL;

    if (input->value > oc->peak)
        oc->peak = input->value;

    if (full || (config->limit != 0u && value > config->limit))
    {
        oc->goodMs = 0u;
        AddTime(&oc->aboveMs, input->elapsed_ms);
        if (oc->aboveMs > oc->longestMs)
            oc->longestMs = (oc->aboveMs < UINT16_MAX) ? (uint16_t)oc->aboveMs : UINT16_MAX;
        if (oc->onMs <= config->start_ms || oc->state == OVERCURRENT_WARNING)
            return;                    /* partida, ou ja avisou */
        oc->state = OVERCURRENT_COUNTING;
        AddTime(&oc->overMs, input->elapsed_ms);
        if (oc->overMs >= config->trip_ms)
            Trip(oc, config);
        return;
    }

    oc->aboveMs = 0u;
    /* Entre 90% e 100% do limite a contagem fica parada, para nao zerar com o ruido. */
    if (config->limit == 0u || value * 10u < (uint32_t)config->limit * 9u)
    {
        oc->state = OVERCURRENT_NORMAL;
        oc->overMs = 0u;
    }
    if (oc->state == OVERCURRENT_NORMAL)
    {
        AddTime(&oc->goodMs, input->elapsed_ms);
        if (oc->goodMs >= OVERCURRENT_GOOD_MS)
            oc->retries = 0u;
    }
}

void Overcurrent_Step(Overcurrent *oc, const Overcurrent_Config *config, const Overcurrent_Input *input)
{
    if (config->mode != OVERCURRENT_WARN && config->mode != OVERCURRENT_PROTECT)
    {
        Overcurrent_Rearm(oc);
        return;
    }

    if (!input->commanded)
    {
        AddTime(&oc->offMs, input->elapsed_ms);
        if (oc->offMs >= OVERCURRENT_REARM_MS)
            Overcurrent_Rearm(oc);
        else if (oc->offMs >= OVERCURRENT_NEW_START_MS && !Overcurrent_IsCut(oc))
            Restart(oc);
    }
    else
    {
        oc->offMs = 0u;
    }

    if (oc->state == OVERCURRENT_BLOCKED)
        return;
    if (oc->state == OVERCURRENT_CUT)
    {
        AddTime(&oc->waitMs, input->elapsed_ms);
        if (oc->waitMs >= config->retry_delay_ms && input->commanded)
        {
            if (oc->retries < UINT8_MAX)
                oc->retries++;
            Restart(oc);
        }
        return;
    }
    if (!input->commanded)
        return;

    AddTime(&oc->onMs, input->elapsed_ms);
    if (input->measured)
    {
        oc->noReadingMs = 0u;
        oc->noReading = false;
        CheckCurrent(oc, config, input);
    }
    else if (input->readable)
    {
        AddTime(&oc->noReadingMs, input->elapsed_ms);
        if (oc->noReadingMs >= OVERCURRENT_NO_READING_MS)
            oc->noReading = true;
    }
}
