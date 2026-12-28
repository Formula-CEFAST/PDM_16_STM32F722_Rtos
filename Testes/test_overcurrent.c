/* Simula a corrente periodo a periodo e testa a protecao de sobrecorrente. Rode com test_output_logic.py. */

#include "Saidas/overcurrent.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PERIOD 10u
#define LIMIT  1000u
#define OK_    500u          /* corrente normal */
#define HIGH   1500u
#define SHORT  4095u

static const Overcurrent_Config base = {
    .limit = LIMIT, .start_ms = 300u, .trip_ms = 50u, .retry_delay_ms = 1000u,
    .max_retry = 3u, .mode = OVERCURRENT_PROTECT,
};
static Overcurrent_Config cfg;
static Overcurrent oc;

/* Um periodo com o comando ligado. Cortada, a saida nao tem corrente nem leitura. */
static void On(Overcurrent *o, uint16_t value)
{
    const bool cut = Overcurrent_IsCut(o);
    const Overcurrent_Input in = { .elapsed_ms = PERIOD, .commanded = true, .readable = !cut,
                                   .measured = !cut, .value = value };
    Overcurrent_Step(o, &cfg, &in);
}

static void OnFor(uint16_t value, unsigned ms)
{
    for (unsigned t = 0u; t < ms; t += PERIOD)
        On(&oc, value);
}

static void OffFor(unsigned ms)
{
    const Overcurrent_Input in = { .elapsed_ms = PERIOD };
    for (unsigned t = 0u; t < ms; t += PERIOD)
        Overcurrent_Step(&oc, &cfg, &in);
}

/* Quanto tempo a saida fica ligada com esta corrente, ate cortar. */
static unsigned TimeToCut(uint16_t value)
{
    unsigned ms = 0u;
    while (!Overcurrent_IsCut(&oc))
    {
        On(&oc, value);
        ms += PERIOD;
        assert(ms < 100000u);
    }
    return ms;
}

/* Quanto tempo ela fica cortada ate tentar de novo. */
static unsigned TimeToRetry(void)
{
    unsigned ms = 0u;
    while (Overcurrent_IsCut(&oc))
    {
        On(&oc, 0u);
        ms += PERIOD;
        assert(ms < 100000u);
    }
    return ms;
}

static void Begin(void)
{
    cfg = base;
    Overcurrent_Reset(&oc);
}

static void BeginRunning(void)
{
    Begin();
    OnFor(OK_, 1000u);
    assert(oc.state == OVERCURRENT_NORMAL);
}

static void Block(void)
{
    while (oc.state != OVERCURRENT_BLOCKED)
        On(&oc, SHORT);
}

static void ShortPeakDoesNotCut(void)
{
    BeginRunning();
    for (int n = 0; n < 100; ++n)
    {
        OnFor(HIGH, 40u);                              /* 10 ms a menos que o tempo */
        assert(oc.state == OVERCURRENT_COUNTING);
        OnFor(OK_, 10u);
        assert(oc.state == OVERCURRENT_NORMAL);
    }
    assert(oc.trips == 0u && oc.peak == HIGH);
}

static void CutsOnTime(void)
{
    BeginRunning();
    assert(TimeToCut(HIGH) == 50u);
    assert(oc.state == OVERCURRENT_CUT && oc.trips == 1u);
    assert(TimeToRetry() == 1000u);

    BeginRunning();
    cfg.trip_ms = 20u;
    assert(TimeToCut(HIGH) == 20u);
    BeginRunning();
    cfg.trip_ms = 0u;
    assert(TimeToCut(HIGH) == 10u);
    BeginRunning();
    cfg.trip_ms = 25u;                                 /* arredonda para o fim do periodo */
    assert(TimeToCut(HIGH) == 30u);
}

static void LimitAndHysteresis(void)
{
    BeginRunning();
    OnFor(LIMIT, 5000u);                               /* igual ao limite nao e acima */
    assert(oc.state == OVERCURRENT_NORMAL);
    OnFor(LIMIT + 1u, 30u);
    OnFor(950u, 1000u);                                /* 90% a 100%: contagem parada */
    assert(oc.state == OVERCURRENT_COUNTING && oc.overMs == 30u);
    OnFor(900u, 10u);                                  /* 90% exatos ainda nao zera */
    assert(oc.overMs == 30u);
    OnFor(899u, 10u);
    assert(oc.state == OVERCURRENT_NORMAL && oc.overMs == 0u);
    assert(TimeToCut(LIMIT + 1u) == 50u);
}

static void FullScaleIsAlwaysOver(void)
{
    BeginRunning();
    cfg.limit = 4095u;                                 /* limite que o ADC nao passa */
    assert(TimeToCut(OVERCURRENT_ADC_FULL) == 50u);
    BeginRunning();
    cfg.limit = 0u;                                    /* sem limite: so o ADC no maximo */
    OnFor(OVERCURRENT_ADC_FULL - 1u, 5000u);
    assert(oc.trips == 0u);
    assert(TimeToCut(SHORT) == 50u);
}

static void History(void)
{
    Begin();
    cfg.zero = 100u;
    OnFor(LIMIT + 100u, 300u);                         /* limite conta a partir do zero */
    assert(oc.longestMs == 0u);
    OnFor(LIMIT + 101u, 40u);
    OnFor(OK_, 10u);
    OnFor(HIGH, 20u);
    OnFor(OK_, 1000u);
    assert(oc.longestMs == 40u && oc.peak == HIGH);
    Overcurrent_ClearHistory(&oc);
    assert(oc.longestMs == 0u && oc.peak == 0u && oc.trips == 0u);

    Begin();
    OnFor(SHORT, 250u);                                /* inclui a partida */
    OnFor(OK_, 10u);
    assert(oc.longestMs == 250u);
}

static void MotorStart(void)
{
    Begin();
    OnFor(SHORT, 300u);                                /* a partida inteira */
    OnFor(OK_, 1000u);
    assert(oc.trips == 0u);

    Begin();
    assert(TimeToCut(SHORT) == 350u);                  /* partida + tempo normal */
    assert(TimeToRetry() == 1000u);
    OnFor(SHORT, 300u);                                /* a nova tentativa tem partida de novo */
    OnFor(OK_, 1000u);
    assert(oc.trips == 1u && oc.retries == 1u);

    OffFor(50u);                                       /* piscada: nao ganha outra partida */
    assert(TimeToCut(HIGH) == 50u);
    BeginRunning();
    OffFor(100u);
    assert(TimeToCut(HIGH) == 350u);
}

static void PermanentShortBlocks(void)
{
    BeginRunning();
    assert(TimeToCut(SHORT) == 50u);
    for (int retry = 1; retry <= 3; ++retry)
    {
        assert(oc.state == OVERCURRENT_CUT);
        assert(TimeToRetry() == 1000u && oc.retries == retry);
        assert(TimeToCut(SHORT) == 350u);
    }
    assert(oc.state == OVERCURRENT_BLOCKED && oc.trips == 4u);
    OnFor(0u, 3600u * 1000u);                          /* 1 hora depois continua */
    assert(oc.state == OVERCURRENT_BLOCKED);

    BeginRunning();
    cfg.max_retry = 0u;
    (void)TimeToCut(SHORT);
    assert(oc.state == OVERCURRENT_BLOCKED);
}

static void IntermittentShort(void)
{
    BeginRunning();
    while (oc.state != OVERCURRENT_BLOCKED)            /* volta a cada 5 s: bloqueia */
    {
        (void)TimeToCut(HIGH);
        if (oc.state == OVERCURRENT_CUT)
        {
            (void)TimeToRetry();
            OnFor(OK_, 5000u);
        }
    }
    assert(oc.trips == 4u);

    BeginRunning();
    for (int n = 0; n < 20; ++n)                       /* funcionou bem por 10 s: zera */
    {
        (void)TimeToCut(HIGH);
        (void)TimeToRetry();
        assert(oc.retries == 1u);
        OnFor(OK_, 9990u);
        assert(oc.retries == 1u);
        OnFor(OK_, 10u);
        assert(oc.retries == 0u);
    }
}

static void Rearm(void)
{
    BeginRunning();
    Block();
    OffFor(990u);
    OnFor(OK_, 100u);
    assert(oc.state == OVERCURRENT_BLOCKED);           /* menos de 1 s nao rearma */
    OffFor(1000u);
    assert(oc.state == OVERCURRENT_NORMAL && oc.retries == 0u && oc.trips == 4u);
    OnFor(OK_, 5000u);
    assert(oc.state == OVERCURRENT_NORMAL);

    Block();
    Overcurrent_Rearm(&oc);                            /* botao do Pitwall */
    assert(!Overcurrent_IsCut(&oc) && oc.retries == 0u && oc.trips == 8u);
    assert(TimeToCut(SHORT) == 350u);
    Overcurrent_Reset(&oc);
    assert(oc.trips == 0u && oc.peak == 0u);
}

static void RetryWaitsForCommand(void)
{
    BeginRunning();
    cfg.retry_delay_ms = 200u;
    (void)TimeToCut(HIGH);
    OffFor(500u);
    assert(oc.state == OVERCURRENT_CUT && oc.retries == 0u);   /* nao gasta tentativa desligada */
    On(&oc, 0u);
    assert(oc.state == OVERCURRENT_NORMAL && oc.retries == 1u);
}

static void RetryForever(void)
{
    BeginRunning();
    cfg.max_retry = OVERCURRENT_RETRY_FOREVER;
    for (int n = 0; n < 1000; ++n)
    {
        (void)TimeToCut(SHORT);
        assert(oc.state == OVERCURRENT_CUT);
        (void)TimeToRetry();
    }
    assert(oc.retries == 255u && oc.trips == 1000u);
}

static void WarnNeverCuts(void)
{
    BeginRunning();
    cfg.mode = OVERCURRENT_WARN;
    OnFor(HIGH, 40u);
    assert(oc.trips == 0u);
    for (int n = 0; n < 1000; ++n)
    {
        On(&oc, SHORT);
        assert(!Overcurrent_IsCut(&oc));
    }
    assert(oc.state == OVERCURRENT_WARNING && oc.trips == 1u);  /* um aviso por vez */
    OnFor(OK_, 10u);
    assert(oc.state == OVERCURRENT_NORMAL);
    OnFor(HIGH, 50u);
    assert(oc.trips == 2u);
}

static void OffModeIgnoresAll(void)
{
    BeginRunning();
    cfg.mode = OVERCURRENT_OFF;
    OnFor(SHORT, 10000u);
    assert(oc.state == OVERCURRENT_NORMAL && oc.trips == 0u);
    cfg = base;
    Block();
    cfg.mode = OVERCURRENT_OFF;
    On(&oc, SHORT);
    assert(!Overcurrent_IsCut(&oc));
}

static void MissingReadings(void)
{
    Overcurrent_Input in = { .elapsed_ms = PERIOD, .commanded = true, .readable = true, .value = SHORT };

    BeginRunning();
    for (int n = 0; n < 9; ++n)
        Overcurrent_Step(&oc, &cfg, &in);
    assert(!oc.noReading);
    Overcurrent_Step(&oc, &cfg, &in);
    assert(oc.noReading);
    for (int n = 0; n < 10000; ++n)
        Overcurrent_Step(&oc, &cfg, &in);
    assert(oc.noReading && oc.state == OVERCURRENT_NORMAL && oc.trips == 0u);  /* avisa, nao corta */
    On(&oc, OK_);
    assert(!oc.noReading);

    in.readable = false;                               /* duty baixo demais para ler: sem aviso */
    for (int n = 0; n < 10000; ++n)
        Overcurrent_Step(&oc, &cfg, &in);
    assert(!oc.noReading && oc.trips == 0u);

    OnFor(HIGH, 40u);                                  /* uma leitura perdida nao zera a contagem */
    in.readable = true;
    Overcurrent_Step(&oc, &cfg, &in);
    On(&oc, HIGH);
    assert(oc.state == OVERCURRENT_CUT);
}

static void LostPeriodsStillCount(void)
{
    BeginRunning();
    const Overcurrent_Input in = { .elapsed_ms = 50u, .commanded = true, .measured = true,
                                   .readable = true, .value = HIGH };
    Overcurrent_Step(&oc, &cfg, &in);
    assert(oc.state == OVERCURRENT_CUT);
}

static void OutputsAreIndependent(void)
{
    Overcurrent out[4] = {0};

    cfg = base;
    for (int bad = 0; bad < 4; ++bad)
    {
        memset(out, 0, sizeof(out));
        for (int n = 0; n < 2000; ++n)
            for (int i = 0; i < 4; ++i)
                On(&out[i], (i == bad) ? SHORT : OK_);
        for (int i = 0; i < 4; ++i)
            assert((out[i].state == OVERCURRENT_BLOCKED) == (i == bad) && (i == bad || out[i].trips == 0u));
    }
}

/* Valores ao acaso: o que tem de valer sempre. */
static void Random(void)
{
    srand(1);
    for (int run = 0; run < 2000; ++run)
    {
        Begin();
        cfg.limit = (uint16_t)(rand() % 4096);
        cfg.start_ms = (uint16_t)(rand() % 500);
        cfg.trip_ms = (uint16_t)(rand() % 200);
        cfg.retry_delay_ms = (uint16_t)(rand() % 2000);
        cfg.max_retry = (uint8_t)(rand() % 5);
        cfg.mode = (uint8_t)(rand() % 4);              /* 3 = invalido, vale como desligada */
        unsigned overRun = 0u;                         /* tempo seguido acima do limite, ligada */

        for (int n = 0; n < 2000; ++n)
        {
            const bool cut = Overcurrent_IsCut(&oc);
            const Overcurrent_Input in = {
                .elapsed_ms = PERIOD, .commanded = rand() % 50 != 0, .readable = !cut,
                .measured = !cut && rand() % 20 != 0,
                .value = (uint16_t)((n / 200) % 2 ? rand() % 4096 : 4095),
            };
            const bool over = in.commanded && in.measured &&
                              (in.value >= OVERCURRENT_ADC_FULL || (cfg.limit && in.value > cfg.limit));
            overRun = over ? overRun + PERIOD : (in.commanded && !in.measured && !cut) ? overRun : 0u;

            Overcurrent_Step(&oc, &cfg, &in);
            const bool cutNow = Overcurrent_IsCut(&oc);

            assert(!cutNow || cfg.mode == OVERCURRENT_PROTECT);
            assert(cut || !cutNow || over);            /* so corta em um periodo acima do limite */
            assert(oc.retries <= cfg.max_retry);
            if (cfg.mode == OVERCURRENT_PROTECT)       /* nunca aguenta mais que partida + tempo */
                assert(cutNow || overRun <= (unsigned)cfg.start_ms + cfg.trip_ms + 2u * PERIOD);
            if (cutNow)
                overRun = 0u;
        }
    }
}

int main(void)
{
    ShortPeakDoesNotCut();
    CutsOnTime();
    LimitAndHysteresis();
    FullScaleIsAlwaysOver();
    History();
    MotorStart();
    PermanentShortBlocks();
    IntermittentShort();
    Rearm();
    RetryWaitsForCommand();
    RetryForever();
    WarnNeverCuts();
    OffModeIgnoresAll();
    MissingReadings();
    LostPeriodsStillCount();
    OutputsAreIndependent();
    Random();
    puts("sobrecorrente: ok");
    return 0;
}
