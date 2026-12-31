/* Testa a logica das saidas no PC. Rode com test_output_logic.py. */

#include "Saidas/output_logic.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NONE { .input = CONFIG_NO_INPUT }
#define COND(in, cmp, on, off) { .input = (in), .compare = (cmp), .on_value = (on), .off_value = (off) }

static PdmConfig defaults;

static void Send(uint32_t id, const uint8_t data[8])
{
    OutputLogic_OnFrame(id, data, 8u);
}

/* O que a interrupcao da CAN fazia antes das tabelas, com os CAN outputs no byte 2. */
static uint8_t oldDuty[8], oldOut[8];
static void OldCode(uint32_t id, const uint8_t data[8])
{
    if (id == 1572u)
        for (int i = 0; i < 8; i++) oldOut[i] = (data[2] >> i) & 1;
    if (id == 1553u)
        for (int i = 0; i < 7; i++) oldDuty[i] = data[i];
    if (id == 1574u)
        oldDuty[7] = data[5] > 0;
}

static uint8_t Duty(uint8_t input)
{
    uint8_t duty = 0u;
    (void)OutputLogic_GetDuty(input, &duty);
    return duty;
}

static void DefaultsMatchOldCode(void)
{
    static const uint32_t ids[] = {1520u, 1522u, 1523u, 1553u, 1572u, 1574u, 1553u | CONFIG_EXTENDED_ID};
    static const struct { Config_OutputId output; int channel; } map[] =
        {{OUT_PC7, 2}, {OUT_PC6, 3}, {OUT_PB14, 4}, {OUT_PC8, 5}};

    for (int o = 0; o < OUT_COUNT; ++o)
        assert(OutputLogic_IsOn((Config_OutputId)o) == (o >= OUT_FIRST_ALWAYS_ON));   /* nada chegou */

    for (int n = 0; n < 200000; ++n)
    {
        uint8_t data[8];
        const uint32_t id = ids[rand() % 7];
        for (int i = 0; i < 8; ++i)
            data[i] = (rand() % 3) ? (uint8_t)(rand() % 101) : (uint8_t)rand();
        if (rand() % 4 == 0)
            data[5] = 0u;
        Send(id, data);
        OldCode(id, data);

        #define CAP(v) ((v) > 100u ? 100u : (v))
        assert(Duty(pdmConfig.servo_input) == CAP(oldDuty[0]));
        assert(Duty(pdmConfig.esc_input) == CAP(oldDuty[1]));
        for (int i = 0; i < 4; ++i)
        {
            assert(OutputLogic_IsOn(map[i].output) == (oldOut[map[i].channel] != 0u));
            assert(Duty(pdmConfig.outputs[map[i].output].duty_input) == CAP(oldDuty[map[i].channel]));
        }
        assert(OutputLogic_IsOn(OUT_ALTERNATOR) == (oldDuty[7] != 0u));
    }
}

/* A conta que estava fixa no servo.c. */
static int OldPulse(int servo, int percent)
{
    if (servo < 2)
        return (int)(2200.0f - (float)((5 + percent * 45 / 100) * 1600) / 100.0f);
    return 1000 + percent * 10;
}

static void Pulses(void)
{
    const PdmConfig saved = pdmConfig;

    for (int s = 0; s < SERVO_COUNT; ++s)
    {
        for (int percent = 0; percent <= 100; ++percent)
        {
            const int diff = OutputLogic_GetPulse((Config_ServoId)s, (uint8_t)percent) - OldPulse(s, percent);
            assert(s < 2 ? abs(diff) <= 16 : diff == 0);
            assert((percent != 0 && percent != 100) || diff == 0);
        }
        assert(OutputLogic_GetPulse((Config_ServoId)s, 255u) == pdmConfig.servos[s].pulse_100_us);
    }
    pdmConfig.servos[SERVO_2] = (Config_Servo){ 500u, 2500u };
    assert(OutputLogic_GetPulse(SERVO_2, 0u) == 500u && OutputLogic_GetPulse(SERVO_2, 25u) == 1000u);
    pdmConfig.servos[SERVO_2] = (Config_Servo){ 2500u, 500u };
    assert(OutputLogic_GetPulse(SERVO_2, 25u) == 2000u && OutputLogic_GetPulse(SERVO_2, 100u) == 500u);
    assert(OutputLogic_GetPulse(SERVO_1, 100u) == 1400u);       /* o outro nao muda */
    pdmConfig = saved;
}

static void SendU16(uint32_t id, int value)
{
    uint8_t data[8] = {0};
    data[0] = (uint8_t)(value >> 8);
    data[1] = (uint8_t)value;
    Send(id, data);
}

static bool Pc8(uint32_t id, int value)
{
    SendU16(id, value);
    return OutputLogic_IsOn(OUT_PC8);
}

static void SetConditions(bool any, Config_Condition a, Config_Condition b)
{
    pdmConfig.outputs[OUT_PC8].any = any;
    pdmConfig.outputs[OUT_PC8].conditions[0] = a;
    pdmConfig.outputs[OUT_PC8].conditions[1] = b;
}

static void Conditions(void)
{
    const Config_Condition none = NONE;
    pdmConfig.inputs[20] = (Config_CanInput){ .id = 100u, .type = CAN_S16, .scale = 0.1f };
    pdmConfig.inputs[21] = (Config_CanInput){ .id = 101u, .type = CAN_U16, .scale = 1.0f };

    const Config_Condition hot = COND(20u, COMPARE_ABOVE, 90.0f, 85.0f);
    const Config_Condition run = COND(21u, COMPARE_ABOVE, 300.0f, 300.0f);

    SetConditions(false, hot, none);
    assert(!OutputLogic_IsOn(OUT_PC8));                      /* mensagem nunca chegou */
    assert(!Pc8(100u, 899));
    assert(!Pc8(100u, 900));                                 /* maior que 90, nao igual */
    assert(Pc8(100u, 901));
    assert(Pc8(100u, 880));                                  /* entre 85 e 90: continua */
    assert(Pc8(100u, 851));
    assert(!Pc8(100u, 849));
    assert(!Pc8(100u, 880));                                 /* entre 85 e 90: nao religa */
    assert(!Pc8(100u, -100));

    SetConditions(false, (Config_Condition)COND(20u, COMPARE_BELOW, 10.0f, 15.0f), none);
    assert(Pc8(100u, -50) && Pc8(100u, 149) && !Pc8(100u, 151) && !Pc8(100u, 120));

    SetConditions(false, (Config_Condition)COND(20u, COMPARE_EQUAL, 12.3f, 0.0f), none);
    assert(Pc8(100u, 123) && !Pc8(100u, 124) && !Pc8(100u, 122));
    SetConditions(false, (Config_Condition)COND(20u, COMPARE_DIFFERENT, 12.3f, 0.0f), none);
    assert(!Pc8(100u, 123) && Pc8(100u, 124));

    SetConditions(false, hot, run);                          /* E: a rotacao nunca chegou */
    assert(!Pc8(100u, 950));
    assert(Pc8(101u, 1000));
    assert(!Pc8(101u, 0));
    assert(Pc8(101u, 1000));
    assert(!Pc8(100u, 200));

    SetConditions(true, hot, run);                           /* OU */
    assert(Pc8(101u, 1000));
    assert(!Pc8(101u, 0));
    assert(Pc8(100u, 950));

    SetConditions(false, none, none);
    assert(!OutputLogic_IsOn(OUT_PC8));                      /* sem condicao: so o duty */
    SetConditions(true, none, none);
    assert(!OutputLogic_IsOn(OUT_PC8));
}

static void AlwaysOn(void)
{
    pdmConfig = defaults;
    OutputLogic_Reset();
    pdmConfig.inputs[20] = (Config_CanInput){ .id = 100u, .type = CAN_S16, .scale = 0.1f };
    pdmConfig.outputs[OUT_ON_A9].conditions[2] = (Config_Condition)COND(20u, COMPARE_ABOVE, 90.0f, 85.0f);

    assert(!OutputLogic_IsOn(OUT_ON_A9));                    /* com condicao: espera a mensagem */
    SendU16(100u, 950);
    assert(OutputLogic_IsOn(OUT_ON_A9));
    SendU16(100u, 870);
    assert(OutputLogic_IsOn(OUT_ON_A9));
    SendU16(100u, 800);
    assert(!OutputLogic_IsOn(OUT_ON_A9));
    assert(OutputLogic_IsOn(OUT_ON_A8) && OutputLogic_IsOn(OUT_ON_C11));

    pdmConfig.outputs[OUT_ON_A9].any = 1u;
    assert(!OutputLogic_IsOn(OUT_ON_A9));
    pdmConfig.outputs[OUT_ON_A9].conditions[2].input = CONFIG_NO_INPUT;
    assert(OutputLogic_IsOn(OUT_ON_A9));                     /* sem condicao: sempre ligada */

    assert(OutputLogic_IsOn(OUT_ON_C9));                     /* PC9: ligada por padrao, e aceita condicao */
    pdmConfig.outputs[OUT_ON_C9].conditions[0] = (Config_Condition)COND(20u, COMPARE_ABOVE, 90.0f, 85.0f);
    assert(!OutputLogic_IsOn(OUT_ON_C9));
    SendU16(100u, 950);
    assert(OutputLogic_IsOn(OUT_ON_C9) && OutputLogic_IsOn(OUT_ON_C11));
}

static void Inputs(void)
{
    const uint8_t coolant[8] = {0, 0, 0, 0, 0, 0, 0x07, 0x9E};     /* 195,0 F */
    const uint8_t minus[8] = {0x80, 0xFF, 0, 0, 0, 0, 0, 0};
    float value;
    uint8_t duty;

    pdmConfig = defaults;
    Send(1522u, coolant);
    assert(OutputLogic_GetInput(12u, &value) && fabsf(value - 90.56f) < 0.01f);

    pdmConfig.inputs[22] = (Config_CanInput){ .id = 102u, .type = CAN_S8, .scale = 1.0f };
    pdmConfig.inputs[23] = (Config_CanInput){ .id = 102u, .type = CAN_U8, .byte = 3u, .scale = 1.0f };
    OutputLogic_OnFrame(102u, minus, 3u);                          /* so 3 bytes */
    assert(OutputLogic_GetInput(22u, &value) && value == -128.0f);
    assert(OutputLogic_GetDuty(22u, &duty) && duty == 0u);
    assert(!OutputLogic_GetInput(23u, &value));                    /* byte 3 nao veio */
    assert(!OutputLogic_GetInput(CONFIG_NO_INPUT, &value));
}

int main(void)
{
    defaults = pdmConfig;
    DefaultsMatchOldCode();
    Pulses();
    Conditions();
    AlwaysOn();
    Inputs();
    puts("logica das saidas: ok");
    return 0;
}
