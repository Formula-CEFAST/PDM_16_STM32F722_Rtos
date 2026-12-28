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
    for (int n = 0; n < 200; ++n)
        Read(1u, 10u);
}

static void Reads(int count)
{
    for (int n = 0; n < count; ++n)
        Read(1u, 10u);
}

static void EachSenseReachesItsOutput(void)
{
    for (int bad = 0; bad < (int)PROTECTED_OUTPUTS; ++bad)
    {
        Begin();
        value[sense[bad]] = 4095u;
        for (int n = 0; n < 20; ++n)
            Read(1u, 10u);
        for (int i = 0; i < (int)PROTECTED_OUTPUTS; ++i)
        {
            if ((outputProtection[i].trips != 0u) != (i == bad))
                printf("%s: %u avisos\n", actuator[i], outputProtection[i].trips);
            assert((outputProtection[i].trips != 0u) == (i == bad));
        }
        assert(!OutputProtection_AnyCut());            /* o padrao so avisa */
    }
}

static void ConfigTimesAreUsed(void)
{
    pdmConfig.outputs[OUT_PC7].trip_ms = 100u;
    Begin();
    value[2] = 4095u;
    Reads(9);
    assert(outputProtection[OUT_PC7].trips == 0u);
    Read(1u, 10u);
    assert(outputProtection[OUT_PC7].trips == 1u);
    OutputProtection_LoadConfig(&pdmConfig);           /* gravar a configuracao zera o historico */
    assert(outputProtection[OUT_PC7].trips == 0u);
}

/* 10 A com 0,01 A por contagem e zero em 100: corta acima de 1100 contagens. */
static void LimitInAmps(void)
{
    const PdmConfig saved = pdmConfig;
    Config_Output *const pc7 = &pdmConfig.outputs[OUT_PC7];
    pc7->max_current = 10.0f;
    pc7->amps_per_count = 0.01f;
    pc7->adc_zero = 100u;
    pc7->trip_ms = 50u;
    assert(PdmConfig_Check(&pdmConfig) == CONFIG_CHECK_OK);

    Begin();
    value[2] = 1099u;
    Reads(100);
    assert(outputProtection[OUT_PC7].trips == 0u);
    value[2] = 1102u;
    Reads(5);
    assert(outputProtection[OUT_PC7].trips == 1u && outputProtection[OUT_PC7].longestMs == 50u);
    assert(outputProtection[OUT_PC7].peak == 1102u);

    pc7->adc_zero = 1000u;                             /* zero alto nao pode prender a contagem */
    pc7->max_current = 0.5f;
    Begin();
    value[2] = 1060u;
    Reads(3);
    value[2] = 1000u;
    Reads(1);
    assert(outputProtection[OUT_PC7].state == OVERCURRENT_NORMAL);

    pc7->max_current = 1000.0f;                        /* o ADC nao mede tanto: vale o maximo dele */
    Begin();
    value[2] = 3999u;
    Reads(100);
    assert(outputProtection[OUT_PC7].trips == 0u);
    value[2] = 4000u;
    Reads(5);
    assert(outputProtection[OUT_PC7].trips == 1u);
    pdmConfig = saved;
}

static void RequestsFromPc(void)
{
    const PdmConfig saved = pdmConfig;
    for (int i = 0; i < (int)PROTECTED_OUTPUTS; ++i)
    {
        pdmConfig.outputs[i].amps_per_count = 0.01f;
        pdmConfig.outputs[i].max_retry = 0u;
        pdmConfig.outputs[i].protection = PROTECTION_PROTECT;
    }
    Begin();
    value[2] = value[1] = 4095u;                       /* PC7 e PC6 */
    Reads(20);
    assert(OutputProtection_IsCut(OUT_PC7) && OutputProtection_IsCut(OUT_PC6));
    assert(OutputProtection_AnyCut() && !OutputProtection_IsCut(OUT_PC8));

    OutputProtection_RequestRearm(1u << OUT_PC6);
    assert(OutputProtection_IsCut(OUT_PC6));           /* so na tarefa das saidas */
    assert(OutputProtection_Update(OUT_PC6, true, false));
    assert(!OutputProtection_IsCut(OUT_PC6) && OutputProtection_IsCut(OUT_PC7));
    assert(!OutputProtection_Update(OUT_PC6, true, false));

    OutputProtection_RequestClear(1u << OUT_PC7);
    (void)OutputProtection_Update(OUT_PC7, true, false);
    assert(outputProtection[OUT_PC7].trips == 0u && outputProtection[OUT_PC7].peak == 0u);
    assert(OutputProtection_IsCut(OUT_PC7) && outputProtection[OUT_PC6].trips == 1u);
    pdmConfig = saved;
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
    LimitInAmps();
    RequestsFromPc();
    TaskJitter();
    AdcStopped();
    OtherOutputsAreIgnored();
    puts("protecao das saidas: ok");
    return 0;
}
