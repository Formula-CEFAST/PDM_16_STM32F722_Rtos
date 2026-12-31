/*
 * Simula cargas reais nas quatro saidas e deixa o codigo da PDM medir e proteger.
 *
 * E o codigo de verdade: CAN -> logica -> PWM -> leitura do ADC2 -> protecao -> corte. Aqui ficam so
 * o motor, o sensor de corrente e o ADC, em passos de 10 us. Rode com simular.py.
 */

#include "Adc/adc_manager.h"
#include "Saidas/output_control.h"
#include "Saidas/output_logic.h"
#include "Saidas/output_protection.h"
#include "Uart/output_test.h"
#include "stm32f7xx_ll_adc.h"

#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STEP_US  10
#define DT       (STEP_US * 1e-6)
#define OUTPUTS  4
#define NEVER    1e9
static const char *const pinName[OUTPUTS] = {"PC7", "PC6", "PB14", "PC8"};
static const int senseOf[OUTPUTS] = {2, 1, 3, 0};      /* SW de cada saida, do esquematico */

/* ================= HAL falso ================= */

TIM_TypeDef fakeTim2, fakeTim3, fakeTim4, fakeTim8, fakeTim12;
ADC_TypeDef fakeAdc1, fakeAdc2;
GPIO_TypeDef fakePorts[3];
uint32_t fakeTick;
TIM_HandleTypeDef htim3 = { &fakeTim3 }, htim12 = { &fakeTim12 };
ADC_HandleTypeDef hadc1 = { &fakeAdc1 }, hadc2 = { &fakeAdc2 };
extern uint16_t adcSwBuffer[ADC2_CHANNEL_COUNT];
extern uint16_t adcBuffer[ADC1_CHANNEL_COUNT];
void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc);

void Error_Handler(void) { abort(); }
void ADC2_UserInit(void) { }
bool ConfigStore_Load(PdmConfig *config) { (void)config; return false; }
bool OutputTest_GetDuty(uint8_t channel, uint8_t *duty) { (void)channel; (void)duty; return false; }

/* A tarefa do ADC2 roda inteira quando a interrupcao a acorda, porque tem prioridade maior. */
static void (*adcTask)(void *);
static jmp_buf adcTaskEnd;
static bool adcTaskAwake;

osThreadId_t osThreadNew(void (*task)(void *), void *argument, const osThreadAttr_t *attributes)
{
    (void)argument; (void)attributes;
    adcTask = task;
    return &adcTask;
}
uint32_t osThreadFlagsSet(osThreadId_t thread, uint32_t flags)
{
    (void)thread;
    adcTaskAwake = true;
    return flags;
}
uint32_t osThreadFlagsWait(uint32_t flags, uint32_t options, uint32_t timeout)
{
    (void)options; (void)timeout;
    if (!adcTaskAwake)
        longjmp(adcTaskEnd, 1);
    adcTaskAwake = false;
    return flags;
}

/* ================= Cargas e sensor ================= */

typedef struct
{
    const char *name;
    double volts, ohms, henries;
    double ke;                    /* V por rad/s, igual a Nm por A */
    double inertia, friction, fan;    /* fan: torque = fan * w^2 */
    double current, speed;
} Motor;

/* Valores plausiveis, nao medidos. */
static const Motor fanMotor   = { "Ventoinha",           12.0, 0.25, 150e-6, 0.040, 6.0e-4, 0.02, 4.2e-6, 0, 0 };
static const Motor waterPump  = { "Bomba de agua",       12.0, 0.30, 120e-6, 0.030, 1.0e-4, 0.03, 2.0e-6, 0, 0 };
static const Motor fuelPump   = { "Bomba de combustivel", 12.0, 0.70, 200e-6, 0.025, 3.0e-5, 0.09, 1.0e-7, 0, 0 };

typedef struct
{
    Motor  motor;
    bool   useMotor;
    double constantAmps;          /* sem motor: corrente fixa com a saida ligada */
    double overloadPerSecond;     /* torque extra, crescendo: rolamento travando aos poucos */
    double stallAt, shortFrom, shortTo;
    double zeroCounts, noiseCounts, spikeChance;
    double ampsPerCount;
    double sensed;                /* pino do ADC, em contagens: o RC atrasa a leitura */
} Load;

static Load load[OUTPUTS];
static double now;                                     /* segundos */
static int outputTaskPhaseUs;                          /* instante da tarefa das saidas no periodo */
static bool jitter;
static double driftChance, nextTask;                   /* > 0: a tarefa escorrega como no FreeRTOS */
static bool adcRunning;

static uint32_t activeCcr[OUTPUTS];                    /* o timer so troca o CCR no inicio do periodo */
static double lastOnTime[OUTPUTS];
static double peakAmps[OUTPUTS];
static FILE *csv;
static int csvOutput;

static uint32_t Ccr(int output)
{
    const uint32_t ccr[OUTPUTS] = { fakeTim3.CCR2, fakeTim3.CCR1, fakeTim12.CCR1, fakeTim3.CCR3 };
    return ccr[output];
}

static double Uniform(void) { return rand() / (double)RAND_MAX; }

static double Amps(Load *l, bool on)
{
    if (now >= l->shortFrom && now < l->shortTo)
        return on ? 100.0 : 0.0;                       /* limite do proprio chip */
    if (!l->useMotor)
        return on ? l->constantAmps : 0.0;

    Motor *const m = &l->motor;
    const double emf = m->ke * m->speed;
    m->current += ((on ? m->volts : 0.0) - m->ohms * m->current - emf) / m->henries * DT;
    if (m->current < 0.0)
        m->current = 0.0;                              /* o diodo nao deixa inverter */
    double torque = m->ke * m->current - m->friction - m->fan * m->speed * m->speed;
    if (l->overloadPerSecond > 0.0)
        torque -= l->overloadPerSecond * now;
    m->speed += torque / m->inertia * DT;
    if (m->speed < 0.0 || now >= l->stallAt)
        m->speed = 0.0;
    return m->current;
}

static uint16_t Convert(Load *l)
{
    double counts = l->sensed + l->zeroCounts + (2.0 * Uniform() - 1.0) * l->noiseCounts;
    if (Uniform() < l->spikeChance)
    {
        static const double spikes[] = { 0.0, 1023.0, 2048.0, 4095.0 };   /* os que a placa ja mostrou */
        counts = spikes[rand() % 4];
    }
    return (uint16_t)(counts < 0.0 ? 0.0 : counts > 4095.0 ? 4095.0 : counts);
}

/* ================= Seletor (SEL0 = PC10, SEL1 = PA15) ================= */

static uint16_t sw56[2][4];                            /* SW5 e SW6: contagens de cada canal */
static uint16_t elsewhere = 4095u;                     /* SW1..SW4 com o seletor fora da posicao 0 */
static int selector, visits, badVisits;
static double sinceMove = 1.0, awaySeconds;

static int SelectorPins(void)
{
    return ((fakePorts[2].ODR & SEL0_Pin) ? 1 : 0) + ((fakePorts[0].ODR & SEL1_Pin) ? 2 : 0);
}

/* Olha os pinos a cada passo. Uma visita com alguma saida contando, em aviso ou cortada e um erro. */
static void WatchSelector(void)
{
    const int position = SelectorPins();
    awaySeconds += (position != 0) ? DT : 0.0;
    sinceMove += DT;
    if (position == selector)
        return;
    if (selector == 0)
    {
        ++visits;
        for (int o = 0; o < OUTPUTS; ++o)
            if (outputProtection[o].state != OVERCURRENT_NORMAL && outputProtection[o].state != OVERCURRENT_BLOCKED)
                ++badVisits;
    }
    selector = position;
    sinceMove = 0.0;
}

/* Logo depois da troca a leitura nao vale nada. O chip leva uns 30 us; aqui sao 1000, de proposito. */
static bool SelectorSettled(void) { return sinceMove > 1e-3; }

/* ================= Tempo ================= */

static void OnePeriod(void)
{
    static uint16_t converted[ADC2_CHANNEL_COUNT];
    const int taskAt = outputTaskPhaseUs + (jitter ? (rand() % 3 - 1) * 1000 : 0);
    double onAmps[OUTPUTS] = {0};

    for (int o = 0; o < OUTPUTS; ++o)
        activeCcr[o] = Ccr(o);

    for (volatile int us = 0; us < (int)ADC_PWM_PERIOD_US; us += STEP_US)
    {
        now += DT;
        fakeTim3.CNT = (uint32_t)us;
        fakeTick = (uint32_t)(now * 1000.0);

        for (int o = 0; o < OUTPUTS; ++o)
        {
            const bool on = (uint32_t)us < activeCcr[o];
            const double amps = Amps(&load[o], on);
            const double target = on ? amps / load[o].ampsPerCount : 0.0;
            load[o].sensed += (target - load[o].sensed) * (DT / 80e-6);
            if (on)
            {
                lastOnTime[o] = now;
                if (amps > onAmps[o])
                    onAmps[o] = amps;
            }
        }

        /* ADC2: comeca em 200, 450, 700... us, 20 us por canal; a interrupcao vem no fim. */
        const int t = us - (int)(ADC_SAMPLE_DELAY_US % ADC_SW_TRIG_PERIOD_US);
        const int inScan = (t % (int)ADC_SW_TRIG_PERIOD_US + (int)ADC_SW_TRIG_PERIOD_US) % (int)ADC_SW_TRIG_PERIOD_US;
        if (adcRunning && t >= 0)
        {
            for (int sw = 0; sw < OUTPUTS; ++sw)
                if (inScan == 20 * sw + 10)
                    for (int o = 0; o < OUTPUTS; ++o)
                        if (senseOf[o] == sw)
                            converted[sw] = Convert(&load[o]);
            if (SelectorPins() != 0 || !SelectorSettled())
                for (int sw = 0; sw < OUTPUTS; ++sw)
                    if (inScan == 20 * sw + 10)
                        converted[sw] = elsewhere;
            if (inScan == 90)
            {
                memcpy(adcSwBuffer, converted, sizeof(converted));
                HAL_ADC_ConvCpltCallback(&hadc2);
                if (adcTaskAwake && setjmp(adcTaskEnd) == 0)
                    adcTask(NULL);
            }
        }
        WatchSelector();
        if (adcRunning && us == (int)ADC_SAMPLE_DELAY_US)   /* ADC1: uma vez por periodo */
        {
            for (int sw = 0; sw < 2; ++sw)
                adcBuffer[sw] = SelectorSettled() ? sw56[sw][selector] : elsewhere;
            adcBuffer[7] = *VREFINT_CAL_ADDR;
        }
        if (adcRunning && us == (int)ADC_SAMPLE_DELAY_US + 180)
            HAL_ADC_ConvCpltCallback(&hadc1);
        if (driftChance > 0.0 ? now >= nextTask : us == taskAt)
        {
            OutputTask(NULL);
            /* osDelay(10) conta do fim do trabalho: se ele passa da virada do tick, a volta dura 11 ms. */
            nextTask = now + 0.010 + (Uniform() < driftChance ? 0.001 : 0.0) - STEP_US * 0.5e-6;
        }
    }

    for (int o = 0; o < OUTPUTS; ++o)
        if (onAmps[o] > peakAmps[o])
            peakAmps[o] = onAmps[o];
    if (csv != NULL)
    {
        const int o = csvOutput;
        uint16_t value[OUTPUTS];
        uint8_t samples[OUTPUTS];
        (void)ADC_GetSwPeriod(value, samples);
        fprintf(csv, "%.3f,%.3f,%u,%u,%d\n", now, onAmps[o], samples[senseOf[o]] ? value[senseOf[o]] : 0u,
                activeCcr[o] / 100u, (int)outputProtection[o].state);
    }
}

static void Run(double seconds)
{
    for (int n = (int)(seconds * 100.0 + 0.5); n > 0; --n)
        OnePeriod();
}

static void SendDuty(int output, uint8_t duty)
{
    static uint8_t data[8];
    static const int byteOf[OUTPUTS] = {2, 3, 4, 5};
    if (output < 0)
        memset(data, 0, sizeof(data));
    else
        data[byteOf[output]] = duty;
    OutputLogic_OnFrame(1553u, data, 8u);
}

static void SendLogic(int output, bool on)             /* CAN output: 100%, com soft start se ativo */
{
    uint8_t data[8] = {0};
    data[2] = on ? (uint8_t)(1u << (output + 2)) : 0u;
    OutputLogic_OnFrame(1572u, data, 8u);
}

/* ================= Cenarios ================= */

/* Com K = 13800 do VND7004: 3k9 mede ate 11,7 A e 500 ohms ate 91 A. */
#define AMPS_3K9 0.00285
#define AMPS_500 0.02224

static PdmConfig defaults;
static int failures;

static void Begin(Config_Protection mode)
{
    static bool started;
    pdmConfig = defaults;
    for (int o = 0; o < OUTPUTS; ++o)
    {
        Config_Output *const c = &pdmConfig.outputs[o];
        c->amps_per_count = (o == OUT_PC7 || o == OUT_PB14) ? (float)AMPS_500 : (float)AMPS_3K9;
        c->protection = (uint8_t)mode;
        load[o] = (Load){ .stallAt = NEVER, .shortFrom = NEVER, .shortTo = NEVER, .noiseCounts = 8.0,
                          .constantAmps = 1.0, .ampsPerCount = c->amps_per_count };
        lastOnTime[o] = 0.0;
        peakAmps[o] = 0.0;
    }
    load[OUT_PC7].motor = waterPump;
    load[OUT_PC6].motor = fuelPump;
    load[OUT_PC8].motor = fanMotor;
    now = 0.0;
    srand(1);
    outputTaskPhaseUs = 5000;
    jitter = false;
    driftChance = nextTask = 0.0;
    adcRunning = true;
    if (PdmConfig_Check(&pdmConfig) != CONFIG_CHECK_OK)
        abort();
    if (!started)
        ADC_Manager_Start();
    started = true;
    fakeTim3.CCR1 = fakeTim3.CCR2 = fakeTim3.CCR3 = fakeTim12.CCR1 = 0u;
}

/* Depois de ajustar pdmConfig e load. */
static void Start(void)
{
    csv = NULL;
    OutputManager_Init();
    SendDuty(-1, 0u);
    SendLogic(0, false);
    Run(0.1);
    for (int o = 0; o < OUTPUTS; ++o)
        Overcurrent_Reset(&outputProtection[o]);
    now = 0.0;
}

static void Record(const char *name, int output)
{
    char path[256];
    snprintf(path, sizeof(path), "%s/%s.csv", getenv("SIM_CSV") ? getenv("SIM_CSV") : ".", name);
    csv = getenv("SIM_CSV") ? fopen(path, "w") : NULL;
    csvOutput = output;
    if (csv != NULL)
        fprintf(csv, "s,amps,counts,duty,state\n");
}

static void EndRecord(void)
{
    if (csv != NULL)
        fclose(csv);
    csv = NULL;
}

#define CHECK(condition) do { if (!(condition)) { ++failures; \
    printf("  FALHOU, linha %d: %s\n", __LINE__, #condition); } } while (0)

static const char *State(int o)
{
    static const char *const names[] = {"normal", "contando", "aviso", "cortada", "bloqueada"};
    return names[outputProtection[o].state];
}

static void Report(const char *name, int o)
{
    const Overcurrent *const oc = &outputProtection[o];
    printf("%-46s %-4s pico %5.1f A, ADC %4u, %4u ms acima, %u cortes: %s\n", name, pinName[o], peakAmps[o],
           oc->peak, oc->longestMs, oc->trips, State(o));
}

/* Varre o ADC inteiro: corta se, e so se, a leitura passar do limite. */
static void Sweep(void)
{
    static const uint8_t duties[] = { 7u, 8u, 10u, 25u, 50u, 75u, 100u };
    int cases = 0;
    for (size_t d = 0; d < sizeof(duties); ++d)
    {
        for (int counts = 0; counts <= 4095; counts += 65)
        {
            for (int zero = 0; zero <= 200; zero += 200)
            {
                Begin(PROTECTION_PROTECT);
                for (int o = 0; o < OUTPUTS; ++o)
                {
                    Config_Output *const c = &pdmConfig.outputs[o];
                    c->start_ms = 50u;
                    c->adc_zero = (uint16_t)zero;
                    c->soft_start = 0u;
                    load[o].noiseCounts = 0.0;
                    load[o].zeroCounts = zero;
                    load[o].constantAmps = counts * load[o].ampsPerCount;
                }
                Start();
                for (int o = 0; o < OUTPUTS; ++o)
                    SendDuty(o, duties[d]);
                Run(0.4);
                for (int o = 0; o < OUTPUTS; ++o)
                {
                    const Config_Output *const c = &pdmConfig.outputs[o];
                    const double limit = c->max_current / c->amps_per_count;
                    const double raw = counts + zero;
                    if (fabs(counts - limit) < 0.02 * limit)
                        continue;                       /* o RC do sensor erra ate 2% com duty baixo */
                    const bool expected = raw >= 4001.0 || counts > limit;
                    if (raw >= 3990.0 && raw < 4060.0)
                        continue;
                    ++cases;
                    if ((outputProtection[o].trips > 0u) != expected)
                    {
                        ++failures;
                        printf("  FALHOU: %s, duty %u%%, ADC %d, zero %d, limite %.0f\n",
                               pinName[o], duties[d], counts, zero, limit);
                    }
                }
            }
        }
    }
    printf("Varredura do ADC, de 0 a 4095 e de 7%% a 100%% de duty: %d casos\n", cases);
}

/* Do curto ate o pino desligar, em varios instantes do periodo e com a tarefa adiantada ou atrasada. */
static void Latency(void)
{
    double worst = 0.0, best = 1.0;
    for (int phase = 1000; phase < 9000; phase += 1000)
    {
        for (int at = 0; at < 10; ++at)
        {
            Begin(PROTECTION_PROTECT);
            outputTaskPhaseUs = phase;
            jitter = true;
            const double when = 1.0 + at * 0.001;
            load[OUT_PC7].shortFrom = when;
            Start();
            SendDuty(OUT_PC7, 100u);
            Run(1.0);
            while (!OutputProtection_IsCut(OUT_PC7) && now < 3.0)
                Run(0.01);
            Run(0.02);
            const double delay = lastOnTime[OUT_PC7] - when;
            CHECK(outputProtection[OUT_PC7].trips == 1u);
            worst = fmax(worst, delay);
            best = fmin(best, delay);
        }
    }
    printf("Curto com trip de 100 ms: o pino desliga entre %.0f e %.0f ms depois\n", best * 1e3, worst * 1e3);
    CHECK(best >= 0.090 && worst <= 0.130);
}

static void FanStart(void)
{
    Begin(PROTECTION_PROTECT);
    load[OUT_PC8].useMotor = true;
    Start();
    Record("ventoinha_soft_start", OUT_PC8);
    SendLogic(OUT_PC8, true);
    Run(4.0);
    EndRecord();
    Report("Ventoinha, partida com soft start", OUT_PC8);
    CHECK(outputProtection[OUT_PC8].trips == 0u);

    Begin(PROTECTION_PROTECT);
    load[OUT_PC8].useMotor = true;
    pdmConfig.outputs[OUT_PC8].soft_start = 0u;
    Start();
    Record("ventoinha_direta", OUT_PC8);
    SendLogic(OUT_PC8, true);
    Run(4.0);
    EndRecord();
    Report("Ventoinha, partida direta", OUT_PC8);
    CHECK(outputProtection[OUT_PC8].trips == 0u);

    Begin(PROTECTION_PROTECT);                         /* por que o padrao nao e 500 ms */
    load[OUT_PC8].useMotor = true;
    pdmConfig.outputs[OUT_PC8].start_ms = 500u;
    Start();
    Record("ventoinha_soft_start_500ms", OUT_PC8);
    SendLogic(OUT_PC8, true);
    Run(4.0);
    EndRecord();
    Report("A mesma, com tempo de partida de 500 ms", OUT_PC8);
    CHECK(outputProtection[OUT_PC8].trips > 0u);
}

static void PumpStart(void)
{
    Begin(PROTECTION_PROTECT);
    load[OUT_PC7].useMotor = load[OUT_PC6].useMotor = true;
    Start();
    Record("bomba_agua_partida", OUT_PC7);
    SendDuty(OUT_PC7, 100u);
    SendDuty(OUT_PC6, 100u);
    Run(3.0);
    EndRecord();
    Report("Bomba de agua, partida direta", OUT_PC7);
    Report("Bomba de combustivel, partida direta", OUT_PC6);
    CHECK(outputProtection[OUT_PC7].trips == 0u && outputProtection[OUT_PC6].trips == 0u);
}

static void Stall(void)
{
    Begin(PROTECTION_PROTECT);
    load[OUT_PC8].useMotor = true;
    load[OUT_PC8].stallAt = 3.0;
    Start();
    Record("ventoinha_travada", OUT_PC8);
    SendLogic(OUT_PC8, true);
    Run(18.0);
    EndRecord();
    Report("Ventoinha trava aos 3 s", OUT_PC8);
    CHECK(outputProtection[OUT_PC8].state == OVERCURRENT_BLOCKED && outputProtection[OUT_PC8].trips == 4u);

    Begin(PROTECTION_PROTECT);
    load[OUT_PC6].useMotor = true;
    load[OUT_PC6].stallAt = 2.0;
    Start();
    Record("combustivel_travada", OUT_PC6);
    SendDuty(OUT_PC6, 100u);
    Run(6.0);
    load[OUT_PC6].stallAt = NEVER;                     /* destravou */
    Run(6.0);
    EndRecord();
    Report("Bomba de combustivel trava de 2 a 6 s e volta", OUT_PC6);
    CHECK(outputProtection[OUT_PC6].state == OVERCURRENT_NORMAL && Ccr(OUT_PC6) > 0u);
}

static void Shorts(void)
{
    Begin(PROTECTION_PROTECT);
    load[OUT_PC7].useMotor = true;
    load[OUT_PC7].shortFrom = 2.0;
    Start();
    Record("bomba_agua_curto", OUT_PC7);
    for (int o = 0; o < OUTPUTS; ++o)
        SendDuty(o, 60u);
    Run(10.0);
    EndRecord();
    Report("Curto na bomba de agua aos 2 s", OUT_PC7);
    CHECK(outputProtection[OUT_PC7].state == OVERCURRENT_BLOCKED);
    for (int o = 1; o < OUTPUTS; ++o)
        CHECK(outputProtection[o].trips == 0u && Ccr(o) > 0u);

    Begin(PROTECTION_PROTECT);                         /* fio encostando: 30 ms a cada 0,3 s */
    Start();
    SendDuty(OUT_PC7, 100u);
    Run(1.0);
    Record("curto_curtinho", OUT_PC7);
    for (int n = 0; n < 20; ++n)
    {
        load[OUT_PC7].shortFrom = now;
        load[OUT_PC7].shortTo = now + 0.030;
        Run(0.3);
    }
    EndRecord();
    Report("Curtos de 30 ms, um a cada 0,3 s", OUT_PC7);
    CHECK(outputProtection[OUT_PC7].trips == 0u);
}

/* Carga subindo devagar: corta quando passa do limite, e nao antes. */
static void SlowOverload(void)
{
    Begin(PROTECTION_PROTECT);
    load[OUT_PC8].useMotor = true;
    load[OUT_PC8].overloadPerSecond = 0.02;
    pdmConfig.outputs[OUT_PC8].max_retry = 0u;
    Start();
    Record("ventoinha_sobrecarga", OUT_PC8);
    SendLogic(OUT_PC8, true);
    Run(2.0);
    double atTrip = 0.0;
    while (!OutputProtection_IsCut(OUT_PC8) && now < 30.0)
    {
        atTrip = load[OUT_PC8].motor.current;
        Run(0.01);
    }
    Run(1.0);
    EndRecord();
    Report("Ventoinha ficando pesada aos poucos", OUT_PC8);
    printf("  limite 10,0 A, cortou com %.1f A\n", atTrip);
    CHECK(OutputProtection_IsCut(OUT_PC8) && atTrip > 9.9 && atTrip < 10.6);
}

/* Corrente a 85% do limite, com ruido e os picos falsos que a placa de bancada ja mostrou. */
static void Noise(void)
{
    static const double spikes[] = { 0.0, 0.05, 0.10, 0.20, 0.30 };
    for (size_t n = 0; n < sizeof(spikes) / sizeof(spikes[0]); ++n)
    {
        for (int high = 0; high <= 1; ++high)
        {
            Begin(PROTECTION_PROTECT);
            for (int o = 0; o < OUTPUTS; ++o)
            {
                load[o].constantAmps = pdmConfig.outputs[o].max_current * (high ? 1.15 : 0.85);
                load[o].noiseCounts = 0.10 * pdmConfig.outputs[o].max_current / load[o].ampsPerCount;
                load[o].spikeChance = spikes[n];
            }
            jitter = true;
            Start();
            for (int o = 0; o < OUTPUTS; ++o)
                SendDuty(o, 50u);
            Run(high ? 3.0 : 60.0);
            unsigned trips = 0u;
            for (int o = 0; o < OUTPUTS; ++o)
                trips += outputProtection[o].trips != 0u;
            printf("Ruido de 10%% e %2.0f%% de leituras falsas, a %d%% do limite: %u de 4 cortaram\n",
                   spikes[n] * 100.0, high ? 115 : 85, trips);
            CHECK(trips == (high ? 4u : 0u));
        }
    }
}

static void WarnAndDeadAdc(void)
{
    Begin(PROTECTION_WARN);
    load[OUT_PC8].useMotor = true;
    load[OUT_PC8].stallAt = 3.0;
    Start();
    Record("ventoinha_travada_so_avisa", OUT_PC8);
    SendLogic(OUT_PC8, true);
    Run(6.0);
    EndRecord();
    Report("Ventoinha trava no modo so avisa", OUT_PC8);
    CHECK(outputProtection[OUT_PC8].trips == 1u && Ccr(OUT_PC8) == 9999u);

    Begin(PROTECTION_PROTECT);
    Start();
    SendDuty(OUT_PC7, 50u);
    Run(1.0);
    adcRunning = false;
    Run(1.0);
    printf("ADC2 para com a saida ligada: aviso %s, saida %s\n",
           outputProtection[OUT_PC7].noReading ? "sim" : "nao", Ccr(OUT_PC7) ? "ligada" : "desligada");
    CHECK(outputProtection[OUT_PC7].noReading && Ccr(OUT_PC7) > 0u);
    adcRunning = true;
    Run(0.1);
    CHECK(!outputProtection[OUT_PC7].noReading);
}

/* SW5 e SW6 lidas por canal, sem mexer em SW1..SW4, com qualquer valor absurdo durante as visitas. */
static void SelectorReads(void)
{
    static const uint16_t absurd[] = { 4095u, 0u, 2500u };
    for (size_t n = 0; n < sizeof(absurd) / sizeof(absurd[0]); ++n)
    {
        for (int duty = 0; duty <= 100; duty += 50)
        {
            Begin(PROTECTION_PROTECT);
            for (int o = 0; o < OUTPUTS; ++o)
            {
                load[o].constantAmps = pdmConfig.outputs[o].max_current * 0.85;
                load[o].noiseCounts = 0.0;
            }
            elsewhere = absurd[n];
            for (int round = 1; round <= 2; ++round)   /* na segunda, todas as correntes mudam */
            {
                for (int p = 0; p < 4; ++p)
                {
                    sw56[0][p] = (uint16_t)(1000 * round + 100 * p);
                    sw56[1][p] = (uint16_t)(1500 * round + 100 * p + 7);
                }
                if (round == 1)
                    Start();
                for (int o = 0; o < OUTPUTS; ++o)
                    SendDuty(o, (uint8_t)duty);
                Run(2.0);
                visits = 0;
                awaySeconds = 0.0;
                const float before[2] = { adcData.smartswitch1_current[0], adcData.smartswitch4_current[0] };
                for (int k = 0; k < 400; ++k)
                {
                    uint8_t shorts;
                    uint16_t rejected, overruns;
                    Run(0.01);
                    ADC_GetDiagnostics(&shorts, &rejected, &overruns);
                    CHECK(shorts == 0u && rejected == 0u && overruns == 0u);
                    CHECK(fabsf(adcData.smartswitch1_current[0] - before[0]) < 2.0f &&
                          fabsf(adcData.smartswitch4_current[0] - before[1]) < 2.0f);
                    for (int o = 0; o < OUTPUTS; ++o)
                        CHECK(outputProtection[o].trips == 0u && !outputProtection[o].noReading &&
                              outputProtection[o].longestMs == 0u &&
                              outputProtection[o].peak <= load[o].constantAmps / load[o].ampsPerCount + 2.0);
                    CHECK(adcData.smartswitch5[0] == sw56[0][0] && adcData.smartswitch6[0] == sw56[1][0]);
                }
                for (int p = 0; p < 4; ++p)
                    CHECK(adcData.smartswitch5[p] == sw56[0][p] && adcData.smartswitch6[p] == sw56[1][p]);
                CHECK(visits >= 11 && visits <= 13);
            }
        }
    }
    printf("Seletor: %d visitas em 4 s, fora da posicao 0 por %.1f%% do tempo\n", visits, awaySeconds / 4.0 * 100.0);
    elsewhere = 4095u;
}

/* Curto em cada instante do ciclo de visitas: quanto a leitura parada atrasa o corte. */
static void SelectorLatency(void)
{
    double worst[2] = {0}, best = 1.0;                 /* [1] = comecou com o seletor fora da 0 */
    int cases[2] = {0};
    for (int value = 0; value <= 4095; value += 4095)
    {
        for (int at = 0; at < 340; at += 2)
        {
            Begin(PROTECTION_PROTECT);
            elsewhere = (uint16_t)value;               /* 0: durante a visita o curto parece nao existir */
            Start();
            SendDuty(OUT_PC7, 100u);
            Run(1.0);
            const double when = 1.0 + at * 0.001;
            load[OUT_PC7].shortFrom = when;
            int away = 0;
            while (!OutputProtection_IsCut(OUT_PC7) && now < 3.0)
            {
                Run(0.01);
                if (now >= when && now < when + 0.010)
                    away = SelectorPins() != 0;
            }
            Run(0.02);
            CHECK(outputProtection[OUT_PC7].trips == 1u);
            const double delay = lastOnTime[OUT_PC7] - when;
            worst[away] = fmax(worst[away], delay);
            best = fmin(best, delay);
            ++cases[away];
        }
    }
    printf("Curto em %d instantes: corta entre %.0f e %.0f ms; se comeca durante a visita (%d), em ate %.0f ms\n",
           cases[0] + cases[1], best * 1e3, fmax(worst[0], worst[1]) * 1e3, cases[1], worst[1] * 1e3);
    CHECK(cases[1] > 0 && best >= 0.090 && worst[0] <= 0.160 && worst[1] <= 0.160);
    elsewhere = 4095u;
}

/* O mesmo, com a tarefa das saidas escorregando por todo o periodo. O pior corte com visita pode passar
   do pior sem visita so pelos 3 periodos que ela descarta. */
static void SelectorLatencyDrift(void)
{
    double worst[2] = {0}, best[2] = {1.0, 1.0};       /* [1] = com visita entre o curto e o corte */
    int cases[2] = {0};
    for (int n = 0; n < 1200; ++n)
    {
        Begin(PROTECTION_PROTECT);
        srand((unsigned)n + 1u);
        elsewhere = (n & 1) ? 4095u : 0u;
        pdmConfig.outputs[OUT_PC7].start_ms = 50u;
        Start();
        driftChance = (n % 3 == 0) ? 0.5 : 0.1;
        nextTask = (n % 100) * 1e-4;
        SendDuty(OUT_PC7, 100u);
        const double when = 0.4 + (n % 337) * 0.001;
        load[OUT_PC7].shortFrom = when;
        int seen = -1;
        while (!OutputProtection_IsCut(OUT_PC7) && now < 2.0)
        {
            Run(0.01);
            if (seen < 0 && now >= when)
                seen = (selector != 0) ? visits - 1 : visits;
        }
        const bool visited = visits > seen;
        Run(0.03);
        CHECK(outputProtection[OUT_PC7].trips == 1u);
        const double delay = lastOnTime[OUT_PC7] - when;
        worst[visited] = fmax(worst[visited], delay);
        best[visited] = fmin(best[visited], delay);
        ++cases[visited];
    }
    printf("Tarefa escorregando: sem visita no meio %d curtos, %.0f a %.0f ms; com visita %d, %.0f a %.0f ms\n",
           cases[0], best[0] * 1e3, worst[0] * 1e3, cases[1], best[1] * 1e3, worst[1] * 1e3);
    CHECK(cases[0] > 300 && cases[1] > 100 && best[0] >= 0.090 && best[1] >= 0.090);
    CHECK(worst[1] - worst[0] <= 0.031);
    elsewhere = 4095u;
}

/* O seletor nao sai da posicao 0 na partida, contando, em aviso ou esperando para tentar de novo. */
static void SelectorWaits(void)
{
    Begin(PROTECTION_PROTECT);
    load[OUT_PC8].useMotor = true;
    load[OUT_PC8].stallAt = 5.0;
    Start();
    Run(0.4);
    SendLogic(OUT_PC8, true);
    Run(0.05);
    visits = 0;
    Run(1.40);
    printf("Ventoinha com soft start: %d visitas na partida", visits);
    CHECK(visits == 0);
    Run(2.0);
    printf(", %d nos 2 s seguintes", visits);
    CHECK(visits >= 5);
    Run(1.18);                                         /* a trava, aos 5 s, ja apareceu na leitura */
    visits = 0;
    while (outputProtection[OUT_PC8].state != OVERCURRENT_BLOCKED && now < 40.0)
        Run(0.01);
    printf(", %d entre travar e bloquear", visits);
    CHECK(visits == 0 && outputProtection[OUT_PC8].trips == 4u);
    visits = 0;
    Run(2.0);
    printf(", %d nos 2 s depois de bloquear\n", visits);
    CHECK(visits >= 5);
}

/* Todos os canais dos dois ADCs, com as saidas ligadas, antes e depois de trocar a frequencia dos servos. */
static void AllAdcChannels(void)
{
    static const uint8_t periods[] = { 20u, 10u, 5u, 20u };
    uint16_t before, rejected, overruns;
    uint8_t shorts;

    Begin(PROTECTION_PROTECT);
    for (int o = 0; o < OUTPUTS; ++o)
    {
        load[o].constantAmps = (400.0 + 100.0 * o) * load[o].ampsPerCount;
        load[o].noiseCounts = 0.0;
    }
    Start();
    ADC_GetDiagnostics(&shorts, &before, &overruns);
    const uint16_t overrunsBefore = overruns;
    for (size_t n = 0; n < sizeof(periods); ++n)
    {
        static PdmConfig config;
        config = pdmConfig;
        config.servo_period_ms = config.esc_period_ms = periods[n];
        Outputs_ApplyConfig(&config);
        for (int o = 0; o < OUTPUTS; ++o)              /* trocar a configuracao esquece o que veio da CAN */
            SendDuty(o, 60u);
        CHECK(fakeTim2.ARR == periods[n] * 1000u - 1u && fakeTim4.ARR == fakeTim2.ARR);
        for (int p = 0; p < 4; ++p)
        {
            sw56[0][p] = (uint16_t)(300 + 100 * p + 10 * (int)n);
            sw56[1][p] = (uint16_t)(1300 + 100 * p + 10 * (int)n);
        }
        for (int i = 2; i <= 6; ++i)                   /* sensores e os 4 spares */
            adcBuffer[i] = (uint16_t)(500 * i + 10 * (int)n);
        Run(4.0);
        const float sw[4] = { adcData.smartswitch1_current[0], adcData.smartswitch2_current[0],
                              adcData.smartswitch3_current[0], adcData.smartswitch4_current[0] };
        for (int o = 0; o < OUTPUTS; ++o)
            CHECK(fabsf(sw[senseOf[o]] - (400.0f + 100.0f * o)) <= 2.0f);
        for (int p = 0; p < 4; ++p)
            CHECK(adcData.smartswitch5[p] == sw56[0][p] && adcData.smartswitch6[p] == sw56[1][p]);
        CHECK(adcData.sensorCurrent == adcBuffer[2]);
        const float spare[4] = { adcData.analogSpare1, adcData.analogSpare2, adcData.analogSpare3, adcData.analogSpare4 };
        for (int i = 0; i < 4; ++i)
            CHECK(fabsf(spare[i] - 3.3f * adcBuffer[3 + i] / 4095.0f) < 1e-3f);
        ADC_GetDiagnostics(&shorts, &rejected, &overruns);
        CHECK(shorts == 0u && rejected == before && overruns == overrunsBefore);
    }
    printf("Canais dos ADCs: SW1 a SW4, 4 da SW5, 4 da SW6, sensores e 4 spares certos a 50, 100 e 200 Hz\n");
}

int main(void)
{
    defaults = pdmConfig;
    FanStart();
    PumpStart();
    Stall();
    Shorts();
    SlowOverload();
    WarnAndDeadAdc();
    Noise();
    Latency();
    Sweep();
    SelectorReads();
    SelectorLatency();
    SelectorLatencyDrift();
    SelectorWaits();
    AllAdcChannels();
    CHECK(badVisits == 0);
    printf(failures ? "simulacao: %d FALHAS\n" : "simulacao das correntes: ok\n", failures);
    return failures != 0;
}
