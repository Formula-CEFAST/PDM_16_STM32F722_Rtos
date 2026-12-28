/* Testa a ligacao entre as leituras do ADC2 e a protecao de cada saida. Rode com test_output_logic.py. */

#include "Saidas/output_protection.h"

#include <assert.h>
#include <stdio.h>

static const char *const actuator[PROTECTED_OUTPUTS] = {"bomba de agua", "bomba de combustivel", "servos", "ventoinha"};
/* Do esquematico: ventoinha = SW1, combustivel = SW2, agua = SW3, servos = SW4. */
static const int sense[PROTECTED_OUTPUTS] = {2, 1, 3, 0};

static uint32_t periods, now;
static uint16_t value[PROTECTION_SENSES];
static uint8_t samples[PROTECTION_SENSES];

static void Read(uint32_t newPeriods, uint32_t ms)
{
    periods += newPeriods;
    now += ms;
    OutputProtection_NewReadings(periods, value, samples, now);
    for (int i = 0; i < (int)PROTECTED_OUTPUTS; ++i)
        assert(!OutputProtection_Update((Config_OutputId)i, true, true));
}

static void Begin(void)
{
    OutputProtection_LoadConfig(&pdmConfig);
    for (int i = 0; i < (int)PROTECTION_SENSES; ++i)
    {
        value[i] = 500u;
        samples[i] = 5u;
    }
    for (int n = 0; n < 100; ++n)
        Read(1u, 10u);
}

static void EachSenseReachesItsOutput(void)
{
    for (int bad = 0; bad < (int)PROTECTED_OUTPUTS; ++bad)
    {
        Begin();
        value[sense[bad]] = 4095u;
        for (int n = 0; n < 10; ++n)
            Read(1u, 10u);
        for (int i = 0; i < (int)PROTECTED_OUTPUTS; ++i)
        {
            if ((outputProtection[i].trips != 0u) != (i == bad))
                printf("%s: %u avisos\n", actuator[i], outputProtection[i].trips);
            assert((outputProtection[i].trips != 0u) == (i == bad));
        }
        assert(!OutputProtection_AnyCut());            /* so avisa */
    }
}

static void ConfigTimesAreUsed(void)
{
    pdmConfig.outputs[OUT_PC7].max_time_overcurrent = 100u;
    Begin();
    value[2] = 4095u;
    for (int n = 0; n < 9; ++n)
        Read(1u, 10u);
    assert(outputProtection[OUT_PC7].trips == 0u);
    Read(1u, 10u);
    assert(outputProtection[OUT_PC7].trips == 1u);
    OutputProtection_LoadConfig(&pdmConfig);           /* gravar a configuracao zera o historico */
    assert(outputProtection[OUT_PC7].trips == 0u);
}

/* A tarefa e o ADC nao andam juntos: o tempo contado tem de ser o do ADC. */
static void TaskJitter(void)
{
    Begin();
    const uint32_t before = outputProtection[OUT_PC7].onMs;
    for (int n = 0; n < 50; ++n)
    {
        Read(1u, 9u);
        Read(0u, 1u);                                  /* nada novo: nao conta duas vezes */
        Read(2u, 20u);
        Read(1u, 10u);
    }
    assert(outputProtection[OUT_PC7].onMs - before == 50u * 40u);
    assert(!outputProtection[OUT_PC7].noReading);
}

static void AdcStopped(void)
{
    Begin();
    value[2] = 4095u;                                  /* valor velho nao pode contar */
    for (int n = 0; n < 9; ++n)
        Read(0u, 10u);
    assert(!outputProtection[OUT_PC7].noReading);
    for (int n = 0; n < 6; ++n)
        Read(0u, 10u);
    for (int i = 0; i < (int)PROTECTED_OUTPUTS; ++i)
        assert(outputProtection[i].noReading && outputProtection[i].trips == 0u);
    value[2] = 500u;
    Read(1u, 10u);
    assert(!outputProtection[OUT_PC7].noReading);

    samples[1] = 0u;                                   /* so o SW2 sem leitura */
    for (int n = 0; n < 20; ++n)
        Read(1u, 10u);
    assert(outputProtection[OUT_PC6].noReading && !outputProtection[OUT_PC7].noReading);
}

static void OtherOutputsAreIgnored(void)
{
    Begin();
    assert(!OutputProtection_Update(OUT_ALTERNATOR, true, true));
    assert(!OutputProtection_IsCut(OUT_ALTERNATOR) && !OutputProtection_IsCut(OUT_ON_C11));
}

int main(void)
{
    EachSenseReachesItsOutput();
    ConfigTimesAreUsed();
    TaskJitter();
    AdcStopped();
    OtherOutputsAreIgnored();
    puts("protecao das saidas: ok");
    return 0;
}
