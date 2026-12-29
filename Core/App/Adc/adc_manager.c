/*
 * adc_manager.c
 *
 *  Created on: Jan 26, 2026
 *      Author: diogo
 *
 * ADC1: canais lentos (SW5, SW6, sensores, spares, VREFINT, temperatura),
 *       1 scan por periodo de PWM, aos 450 us da fase ligada.
 * ADC2: sense do SW1..SW4, 1 scan a cada 250 us, so vale a amostra
 *       tirada com a saida ligada e ja assentada.
 */
#include "app_data.h"
#include "adc_manager.h"
#include "Vigia/heartbeat.h"
#include "stm32f7xx_ll_adc.h"

extern ADC_HandleTypeDef hadc1;

/* ================= ADC1 ================= */

#define ADC_CHANNEL_COUNT    9    /* 7 do CubeMX + VREFINT + temperatura */

/* Ordem do scan do ADC1 */
#define ADC_IDX_SW5      0   /* IN12 PC2 */
#define ADC_IDX_SW6      1   /* IN9  PB1 */
#define ADC_IDX_SENSORS  2   /* IN13 PC3 */
#define ADC_IDX_SPARE1   3   /* IN5  PA5 */
#define ADC_IDX_SPARE2   4   /* IN4  PA4 */
#define ADC_IDX_SPARE3   5   /* IN2  PA2 */
#define ADC_IDX_SPARE4   6   /* IN3  PA3 */
#define ADC_IDX_VREFINT  7
#define ADC_IDX_MCUTEMP  8

#define ADC_FILTER_WINDOW    3u    /* mediana dos ultimos 3 periodos (30 ms) */
#define ADC_VREF_TOLERANCE   10u   /* +- contagens aceites no VREFINT */

#if (ADC_CHANNEL_COUNT != ADC1_CHANNEL_COUNT)
#error "ADC1_CHANNEL_COUNT (adc.h) diferente de ADC_CHANNEL_COUNT"
#endif

uint16_t adcBuffer[ADC_CHANNEL_COUNT];   /* DMA do ADC1 */

/* Contadores do ADC1 para o CubeMonitor */
typedef struct
{
    uint32_t scans;          /* scans recebidos                */
    uint32_t vrefRejected;   /* scans descartados pelo VREFINT */
} AdcStats_t;

volatile AdcStats_t adcStats;

static uint16_t adcWindow[ADC_CHANNEL_COUNT][ADC_FILTER_WINDOW];
static uint8_t  adcWindowPos = 0;
static uint8_t  adcWindowCount = 0;
static uint16_t adcOut[ADC_CHANNEL_COUNT];   /* mediana de cada canal */

static uint16_t adcVrefRef = 0;      /* referencia do VREFINT */
static uint16_t adcVrefCand = 0;     /* candidato a nova referencia */
static uint8_t  adcVrefBadRun = 0;   /* scans seguidos fora da referencia */

/* ================= SELETOR (SEL0 e SEL1) =================
   SW5 e SW6 tem 4 canais e uma leitura so. O seletor escolhe o canal, e e o mesmo das SW1..SW4, que
   sao a protecao. Fica na posicao 0 e visita a 1, a 2 e a 3, uma por vez: um periodo para trocar, um
   para ler e um para voltar. SW1..SW4 nao valem nesses 3 periodos. */
#define SELECTOR_WAIT_PERIODS  30u    /* entre visitas: cada posicao e lida cerca de 1 vez por segundo */
#define SELECTOR_POSITIONS     3u     /* fora a 0 */

typedef enum { SELECTOR_HOME = 0, SELECTOR_MOVING, SELECTOR_READING, SELECTOR_RETURNING } Selector_Step;

static volatile Selector_Step selectorStep;
static volatile uint8_t selectorPosition;      /* a da visita atual, ou da ultima */
static volatile bool selectorAllowed;
static uint8_t selectorWait;
static uint16_t selectorWindow[SELECTOR_POSITIONS][2][ADC_FILTER_WINDOW];   /* [1] = SW6 */
static uint8_t selectorVisits[SELECTOR_POSITIONS];

static void Selector_Write(uint8_t position);
static void Selector_NextPeriod(void);
static void Selector_Store(void);

static uint8_t  ADC_VrefOk(uint16_t v);
static void     ADC_FilterWindow(void);
static void     ADC_SortU16(uint16_t *v, uint8_t n);
static uint16_t ADC_MedianOfSorted(const uint16_t *s, uint8_t n);

/* ================= ADC2: SW1..SW4 ================= */

#define ADC_SW_CONV_TIME_US    ADC_CONVS_TIME_US(1UL)                         /* 20 us */
#define ADC_SW_SCAN_US         (ADC2_CHANNEL_COUNT * ADC_SW_CONV_TIME_US)     /* 80 us */
#define ADC_SW_MAX_PER_CYCLE   (ADC_PWM_PERIOD_US / ADC_SW_TRIG_PERIOD_US)    /* 40 */
#define ADC_SW_TRIG_OFFSET_US  (ADC_SAMPLE_DELAY_US % ADC_SW_TRIG_PERIOD_US)  /* 200 */
#define ADC_SW_SETTLE_US       ADC_SAMPLE_DELAY_US   /* espera do RC do sense */

/* Diagnostico com a saida desligada (curto ao +12 V): o chip poe o sense no nivel
   de falha (5..6.6 V, satura o ADC). Leitura valida 750 us depois de desligar (tDSTKON max). */
#define ADC_SW_OFF_SETTLE_US   750u
#define ADC_SW_SHORT_VBAT_MIN  3000u   /* contagens (~2.4 V no pino) */

#if (ADC_PWM_PERIOD_US % ADC_SW_TRIG_PERIOD_US) != 0u
#error "ADC_SW_TRIG_PERIOD_US tem de dividir ADC_PWM_PERIOD_US"
#endif
#if (ADC_SW_TRIG_PERIOD_US <= ADC_SW_SCAN_US)
#error "ADC_SW_TRIG_PERIOD_US tem de ser maior que um scan do ADC2"
#endif

/* CCR de cada saida, na ordem do scan do ADC2 */
static volatile uint32_t * const adcSwCcr[ADC2_CHANNEL_COUNT] =
{
    &TIM3->CCR3,    /* SW1 <- driver 4 */
    &TIM3->CCR1,    /* SW2 <- driver 0 */
    &TIM3->CCR2,    /* SW3 <- driver 3 */
    &TIM12->CCR1,   /* SW4 <- driver 2 */
};

uint16_t adcSwBuffer[ADC2_CHANNEL_COUNT];   /* DMA do ADC2 */

/* Estado do SW1..SW4 para o CubeMonitor */
typedef struct
{
    uint16_t lastCycle[ADC2_CHANNEL_COUNT];     /* mediana do ultimo periodo (0 = nao medido) */
    uint16_t filtered[ADC2_CHANNEL_COUNT];      /* mediana dos ultimos 3 periodos -> adcData  */
    uint8_t  validPerCycle[ADC2_CHANNEL_COUNT]; /* amostras validas no ultimo periodo         */
    uint16_t offLevel[ADC2_CHANNEL_COUNT];      /* sense com a saida desligada (3 periodos)   */
    uint8_t  offValidPerCycle[ADC2_CHANNEL_COUNT]; /* amostras OFF validas no ultimo periodo  */
    uint8_t  shortToVbat;                       /* bit n = SWn+1 em curto ao +12 V            */
    uint32_t cycles;                            /* periodos de PWM fechados                   */
    uint32_t overruns;                          /* periodos perdidos (tarefa ocupada)         */
} AdcSwState_t;

volatile AdcSwState_t adcSw;

/* Dois buffers: a interrupcao enche um e a tarefa processa o outro.
   [0] = amostras com a saida ligada, [1] = com a saida desligada */
static uint16_t adcSwCycleBuf[2][2][ADC2_CHANNEL_COUNT][ADC_SW_MAX_PER_CYCLE];
static uint8_t  adcSwCycleN[2][2][ADC2_CHANNEL_COUNT];
static bool     adcSwSkip[2];                /* periodo com o seletor fora da posicao 0 */
#define SW_ON   0u
#define SW_OFF  1u
static volatile uint8_t adcSwFill = 0u;
static volatile uint8_t adcSwPending = 0u;
static uint16_t adcSwPrevTrig = 0xFFFFu;

/* Janela dos ultimos 3 periodos, para ON e OFF */
static uint16_t adcSwWin[2][ADC2_CHANNEL_COUNT][ADC_FILTER_WINDOW];
static uint8_t  adcSwWinOk[2][ADC2_CHANNEL_COUNT][ADC_FILTER_WINDOW];
static uint8_t  adcSwWinPos = 0;

#define ADC_SW_FLAG_CYCLE  0x0001u
static osThreadId_t adcSwTaskHandle;
static StaticTask_t adcSwTaskCb;
static uint32_t     adcSwTaskStack[256];

static void ADC_SW_Task(void *argument);
static void ADC_SW_OnScan(void);
static void ADC_SW_EndCycleIsr(void);
static void ADC_SW_CloseCycle(uint8_t buf);
static void ADC_SW_Publish(void);


/* ================= ARRANQUE ================= */

/* Liga os dois ADCs com DMA e cria a tarefa que processa o SW1..SW4.
   Os timers que disparam os ADCs sao ligados depois, em OutputManager_Init. */
void ADC_Manager_Start()
{
    Selector_Write(0u);

    HAL_ADC_Start_DMA(&hadc1, (uint32_t*)adcBuffer, ADC_CHANNEL_COUNT);

    const osThreadAttr_t adcSwTaskAttr = {
        .name       = "adcSwTask",
        .cb_mem     = &adcSwTaskCb,
        .cb_size    = sizeof(adcSwTaskCb),
        .stack_mem  = adcSwTaskStack,
        .stack_size = sizeof(adcSwTaskStack),
        .priority   = (osPriority_t)osPriorityHigh,
    };
    adcSwTaskHandle = osThreadNew(ADC_SW_Task, NULL, &adcSwTaskAttr);
    if (adcSwTaskHandle == NULL)
        Error_Handler();

    ADC2_UserInit();
    HAL_ADC_Start_DMA(&hadc2, (uint32_t*)adcSwBuffer, ADC2_CHANNEL_COUNT);
}

static void Selector_Write(uint8_t position)
{
    HAL_GPIO_WritePin(SEL0_GPIO_Port, SEL0_Pin, (position & 1u) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(SEL1_GPIO_Port, SEL1_Pin, (position & 2u) ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

void ADC_AllowSelector(bool allowed)
{
    selectorAllowed = allowed;
}

/* Chamada pela interrupcao no comeco de cada periodo, antes de o ADC1 ler. */
static void Selector_NextPeriod(void)
{
    switch (selectorStep)
    {
        case SELECTOR_HOME:
            if (selectorWait < SELECTOR_WAIT_PERIODS)
                selectorWait++;
            else if (selectorAllowed)
            {
                selectorWait = 1u;
                selectorPosition = (uint8_t)(selectorPosition % SELECTOR_POSITIONS + 1u);
                Selector_Write(selectorPosition);
                selectorStep = SELECTOR_MOVING;
            }
            break;
        case SELECTOR_MOVING:
            selectorStep = SELECTOR_READING;
            break;
        case SELECTOR_READING:
            Selector_Write(0u);
            selectorStep = SELECTOR_RETURNING;
            break;
        default:
            selectorStep = SELECTOR_HOME;
            break;
    }
}

/* Guarda a leitura da visita: mediana das ultimas 3. */
static void Selector_Store(void)
{
    const uint8_t p = (uint8_t)(selectorPosition - 1u);
    const uint8_t slot = (uint8_t)(selectorVisits[p] % ADC_FILTER_WINDOW);
    float *const out[2] = { &adcData.smartswitch5[selectorPosition], &adcData.smartswitch6[selectorPosition] };

    selectorWindow[p][0][slot] = adcBuffer[ADC_IDX_SW5];
    selectorWindow[p][1][slot] = adcBuffer[ADC_IDX_SW6];
    /* Conta 1, 2, 3 e depois gira entre 3, 4 e 5: o resto da divisao da a posicao. */
    selectorVisits[p] = (selectorVisits[p] < 5u) ? (uint8_t)(selectorVisits[p] + 1u) : 3u;
    const uint8_t n = (selectorVisits[p] < ADC_FILTER_WINDOW) ? selectorVisits[p] : ADC_FILTER_WINDOW;

    for (uint8_t sw = 0; sw < 2u; sw++)
    {
        uint16_t sorted[ADC_FILTER_WINDOW];
        for (uint8_t i = 0; i < n; i++)
            sorted[i] = selectorWindow[p][sw][i];
        ADC_SortU16(sorted, n);
        *out[sw] = ADC_MedianOfSorted(sorted, n);
    }
}


/* ================= ADC1 ================= */

/* Chamada pelo DMA no fim de cada scan (ADC1 e ADC2).
   ADC1: descarta o scan se o VREFINT estiver estranho, senao filtra e publica. */
void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)
{
    if (hadc->Instance == ADC2)
    {
        ADC_SW_OnScan();
        return;
    }
    if (hadc->Instance != ADC1)
        return;

    adcStats.scans++;

    if (!ADC_VrefOk(adcBuffer[ADC_IDX_VREFINT]))
    {
        adcStats.vrefRejected++;
        return;   /* scan perturbado: adcData fica como esta */
    }

    if (selectorStep == SELECTOR_READING)
        Selector_Store();
    if (selectorStep != SELECTOR_HOME)
    {
        adcBuffer[ADC_IDX_SW5] = adcOut[ADC_IDX_SW5];     /* outro canal: repete o ultimo valor do 0 */
        adcBuffer[ADC_IDX_SW6] = adcOut[ADC_IDX_SW6];
    }

    for (uint8_t ch = 0; ch < ADC_CHANNEL_COUNT; ch++)
        adcWindow[ch][adcWindowPos] = adcBuffer[ch];
    if (++adcWindowPos >= ADC_FILTER_WINDOW)
        adcWindowPos = 0;
    if (adcWindowCount < ADC_FILTER_WINDOW)
        adcWindowCount++;

    ADC_FilterWindow();
    ADC_ProcessData();
}

/* Diz se o VREFINT deste scan e confiavel (perto da referencia).
   A referencia so muda se o VDDA mudar mesmo: 8 scans seguidos no mesmo valor novo. */
static uint8_t ADC_VrefOk(uint16_t v)
{
    /* Faixa possivel do VREFINT para VDDA entre 3.0 e 3.6 V */
    const uint32_t cal  = (uint32_t)(*VREFINT_CAL_ADDR);
    const uint32_t vMin = (cal * VREFINT_CAL_VREF) / 3600u;
    const uint32_t vMax = (cal * VREFINT_CAL_VREF) / 3000u;

    if (adcVrefRef == 0u)
        adcVrefRef = (uint16_t)cal;

    const uint16_t d = (v > adcVrefRef) ? (v - adcVrefRef) : (adcVrefRef - v);
    if (d <= ADC_VREF_TOLERANCE)
    {
        adcVrefRef = (uint16_t)(((uint32_t)adcVrefRef * 7u + v + 4u) / 8u);
        adcVrefBadRun = 0u;
        return 1u;
    }

    if ((v < vMin) || (v > vMax))
    {
        adcVrefBadRun = 0u;   /* impossivel para um VDDA real: glitch */
        return 0u;
    }

    const uint16_t dc = (v > adcVrefCand) ? (v - adcVrefCand) : (adcVrefCand - v);
    if ((adcVrefBadRun == 0u) || (dc > ADC_VREF_TOLERANCE))
    {
        adcVrefCand = v;
        adcVrefBadRun = 1u;
        return 0u;
    }
    if (++adcVrefBadRun >= 8u)
    {
        adcVrefRef = adcVrefCand;
        adcVrefBadRun = 0u;
    }
    return 0u;
}

/* Calcula a mediana dos ultimos 3 scans bons de cada canal do ADC1 (vai para adcOut). */
static void ADC_FilterWindow(void)
{
    uint16_t sorted[ADC_FILTER_WINDOW];

    for (uint8_t ch = 0; ch < ADC_CHANNEL_COUNT; ch++)
    {
        for (uint8_t i = 0; i < adcWindowCount; i++)
            sorted[i] = adcWindow[ch][i];
        ADC_SortU16(sorted, adcWindowCount);
        adcOut[ch] = ADC_MedianOfSorted(sorted, adcWindowCount);
    }
}

/* Converte um valor cru de 12 bits em volts (0..3.3 V). */
float ADC_RawToVoltage(uint16_t raw)
{
    return (3.3f * raw) / 4095.0f;
}

/* Passa os valores filtrados do ADC1 para o adcData (VDDA, temperatura, spares, SW5/SW6, sensores). */
void ADC_ProcessData(void)
{
    uint16_t vrefRaw = adcOut[ADC_IDX_VREFINT];
    if (vrefRaw != 0u)
    {
        uint32_t vdda_mV = __LL_ADC_CALC_VREFANALOG_VOLTAGE(vrefRaw, LL_ADC_RESOLUTION_12B);
        adcData.vref = (float)vdda_mV / 1000.0f;
        adcData.temperature = (float)__LL_ADC_CALC_TEMPERATURE(vdda_mV, adcOut[ADC_IDX_MCUTEMP], LL_ADC_RESOLUTION_12B);
    }

    adcData.analogSpare1 = ADC_RawToVoltage(adcOut[ADC_IDX_SPARE1]);
    adcData.analogSpare2 = ADC_RawToVoltage(adcOut[ADC_IDX_SPARE2]);
    adcData.analogSpare3 = ADC_RawToVoltage(adcOut[ADC_IDX_SPARE3]);
    adcData.analogSpare4 = ADC_RawToVoltage(adcOut[ADC_IDX_SPARE4]);

    /* Os canais 1 a 3 vem de Selector_Store. */
    adcData.smartswitch5[0] = adcOut[ADC_IDX_SW5];
    adcData.smartswitch6[0] = adcOut[ADC_IDX_SW6];

    /* B17 tem SEL0/SEL1 no GND e os 4 canais em paralelo: mede so a parte do canal 0 */
    adcData.sensorCurrent = adcOut[ADC_IDX_SENSORS];
}


/* ================= ADC2: SW1..SW4 ================= */

/* Interrupcao de cada scan do ADC2 (a cada 250 us): separa as amostras com a saida ligada
   (ja assentada) e com a saida desligada (para o curto ao +12 V). No inicio de um periodo novo, fecha o anterior. */
static void ADC_SW_OnScan(void)
{
    /* Em que momento do periodo de PWM este scan foi disparado */
    int32_t t = (int32_t)TIM3->CNT - (int32_t)ADC_SW_SCAN_US - (int32_t)ADC_SW_TRIG_OFFSET_US;
    while (t < 0)
        t += (int32_t)ADC_PWM_PERIOD_US;
    const uint16_t trig = (uint16_t)(((uint32_t)t / ADC_SW_TRIG_PERIOD_US) * ADC_SW_TRIG_PERIOD_US
                                     + ADC_SW_TRIG_OFFSET_US) % ADC_PWM_PERIOD_US;

    if ((adcSwPrevTrig != 0xFFFFu) && (trig < adcSwPrevTrig))
        ADC_SW_EndCycleIsr();
    adcSwPrevTrig = trig;

    const uint8_t f = adcSwFill;

    for (uint8_t ch = 0; ch < ADC2_CHANNEL_COUNT; ch++)
    {
        const uint32_t convStart = (uint32_t)trig + (uint32_t)ch * ADC_SW_CONV_TIME_US;
        const uint32_t convEnd   = convStart + ADC_SW_CONV_TIME_US;
        const uint32_t ccr       = *adcSwCcr[ch];
        uint8_t ph;

        if ((convStart >= ADC_SW_SETTLE_US) && (convEnd <= ccr))
            ph = SW_ON;
        else if ((convStart >= ccr + ADC_SW_OFF_SETTLE_US) && (convEnd <= ADC_PWM_PERIOD_US))
            ph = SW_OFF;
        else
            continue;   /* transicao: amostra nao vale */

        if (adcSwCycleN[f][ph][ch] < ADC_SW_MAX_PER_CYCLE)
            adcSwCycleBuf[f][ph][ch][adcSwCycleN[f][ph][ch]++] = adcSwBuffer[ch];
    }
}

/* Fim de um periodo de PWM: entrega o buffer cheio a tarefa e passa a encher o outro.
   Se a tarefa ainda estiver ocupada, este periodo e descartado (conta em overruns). */
static void ADC_SW_EndCycleIsr(void)
{
    if (adcSwPending)
    {
        adcSw.overruns++;
    }
    else
    {
        adcSwFill = (uint8_t)(adcSwFill ^ 1u);
        adcSwPending = 1u;
        (void)osThreadFlagsSet(adcSwTaskHandle, ADC_SW_FLAG_CYCLE);
    }

    Selector_NextPeriod();
    adcSwSkip[adcSwFill] = selectorStep != SELECTOR_HOME;

    for (uint8_t ch = 0; ch < ADC2_CHANNEL_COUNT; ch++)
    {
        adcSwCycleN[adcSwFill][SW_ON][ch]  = 0u;
        adcSwCycleN[adcSwFill][SW_OFF][ch] = 0u;
    }
}

/* Tarefa que espera o aviso de fim de periodo e processa o buffer pronto. */
static void ADC_SW_Task(void *argument)
{
    (void)argument;
    for (;;)
    {
        (void)osThreadFlagsWait(ADC_SW_FLAG_CYCLE, osFlagsWaitAny, osWaitForever);
        if (adcSwPending)
        {
            ADC_SW_CloseCycle((uint8_t)(adcSwFill ^ 1u));
            adcSwPending = 0u;
            Heartbeat_Alive(HEARTBEAT_ADC);
        }
    }
}

/* Mediana das amostras de um periodo; guarda-a na janela (so conta se houve amostras). */
static uint16_t ADC_SW_PeriodValue(uint8_t buf, uint8_t ph, uint8_t ch)
{
    uint16_t *const s = adcSwCycleBuf[buf][ph][ch];
    const uint8_t n = adcSwCycleN[buf][ph][ch];

    ADC_SortU16(s, n);
    const uint16_t value = ADC_MedianOfSorted(s, n);

    adcSwWin[ph][ch][adcSwWinPos]   = value;
    adcSwWinOk[ph][ch][adcSwWinPos] = (n > 0u) ? 1u : 0u;
    return value;
}

/* Mediana dos ultimos 3 periodos que tiveram amostras (0 se nenhum teve). */
static uint16_t ADC_SW_WindowValue(uint8_t ph, uint8_t ch)
{
    uint16_t sorted[ADC_FILTER_WINDOW];
    uint8_t  k = 0;
    for (uint8_t i = 0; i < ADC_FILTER_WINDOW; i++)
    {
        if (adcSwWinOk[ph][ch][i])
            sorted[k++] = adcSwWin[ph][ch][i];
    }
    ADC_SortU16(sorted, k);
    return ADC_MedianOfSorted(sorted, k);
}

/* Fecha um periodo: corrente (saida ligada) e nivel com a saida desligada de cada SW,
   filtrados pelos ultimos 3 periodos. Nivel OFF alto = curto ao +12 V. */
static void ADC_SW_CloseCycle(uint8_t buf)
{
    adcSw.cycles++;

    /* As leituras sao de outro canal, da temperatura ou do VCC. Sem amostras, a protecao espera; o
       filtro e o aviso de curto ficam como estavam. */
    if (adcSwSkip[buf])
    {
        for (uint8_t ch = 0; ch < ADC2_CHANNEL_COUNT; ch++)
            adcSw.validPerCycle[ch] = adcSw.offValidPerCycle[ch] = 0u;
        return;
    }

    for (uint8_t ch = 0; ch < ADC2_CHANNEL_COUNT; ch++)
    {
        adcSw.lastCycle[ch]        = ADC_SW_PeriodValue(buf, SW_ON, ch);
        adcSw.validPerCycle[ch]    = adcSwCycleN[buf][SW_ON][ch];
        (void)ADC_SW_PeriodValue(buf, SW_OFF, ch);
        adcSw.offValidPerCycle[ch] = adcSwCycleN[buf][SW_OFF][ch];
    }
    if (++adcSwWinPos >= ADC_FILTER_WINDOW)
        adcSwWinPos = 0;

    uint8_t shorts = 0u;
    for (uint8_t ch = 0; ch < ADC2_CHANNEL_COUNT; ch++)
    {
        adcSw.filtered[ch] = ADC_SW_WindowValue(SW_ON, ch);
        adcSw.offLevel[ch] = ADC_SW_WindowValue(SW_OFF, ch);
        if (adcSw.offLevel[ch] >= ADC_SW_SHORT_VBAT_MIN)
            shorts |= (uint8_t)(1u << ch);
    }
    adcSw.shortToVbat = shorts;

    ADC_SW_Publish();
}

/* So a corrente do canal 0 e medida: a tensao, a temperatura e o canal 1 ficam em zero. */
static void ADC_SW_Publish(void)
{
    adcData.smartswitch1_current[0] = adcSw.filtered[0];
    adcData.smartswitch2_current[0] = adcSw.filtered[1];
    adcData.smartswitch3_current[0] = adcSw.filtered[2];
    adcData.smartswitch4_current[0] = adcSw.filtered[3];
}


/* ================= UTILITARIOS ================= */

/* Ordena n valores do menor para o maior (insercao; n e sempre pequeno). */
static void ADC_SortU16(uint16_t *v, uint8_t n)
{
    for (uint8_t i = 1; i < n; i++)
    {
        uint16_t x = v[i];
        int8_t j = (int8_t)i - 1;
        while (j >= 0 && v[j] > x)
        {
            v[j + 1] = v[j];
            j--;
        }
        v[j + 1] = x;
    }
}

/* Devolve a mediana de uma lista ja ordenada (0 se estiver vazia). */
static uint16_t ADC_MedianOfSorted(const uint16_t *s, uint8_t n)
{
    if (n == 0u)
        return 0u;
    if (n & 1u)
        return s[n / 2u];
    return (uint16_t)(((uint32_t)s[n / 2u - 1u] + s[n / 2u] + 1u) / 2u);
}

void ADC_GetDiagnostics(uint8_t *shortToVbat, uint16_t *adc1Rejected, uint16_t *adc2Overruns)
{
    *shortToVbat  = adcSw.shortToVbat;
    *adc1Rejected = (uint16_t)adcStats.vrefRejected;
    *adc2Overruns = (uint16_t)adcSw.overruns;
}

uint32_t ADC_GetSwPeriod(uint16_t value[ADC2_CHANNEL_COUNT], uint8_t samples[ADC2_CHANNEL_COUNT])
{
    taskENTER_CRITICAL();
    for (uint8_t ch = 0; ch < ADC2_CHANNEL_COUNT; ch++)
    {
        value[ch]   = adcSw.lastCycle[ch];
        samples[ch] = adcSw.validPerCycle[ch];
    }
    const uint32_t periods = adcSw.cycles + adcSw.overruns;
    taskEXIT_CRITICAL();
    return periods;
}
