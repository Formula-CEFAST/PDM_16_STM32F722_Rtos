/*
 * adc_manager.c
 *
 *  Created on: Jan 26, 2026
 *      Author: diogo
 */
#include "app_data.h"
#include "adc_manager.h"
#include "stm32f7xx_ll_adc.h"

extern ADC_HandleTypeDef hadc1;
#define K0 0.0224719
#define K1 0.0224719
#define K2 0.0224719
#define K3 0.0224719
#define K4 0.0224719

/* ===================================================================
 * ADC1: canais lentos, 1 scan por periodo de PWM (TIM3 CH4, 450 us)
 * =================================================================== */
#define ADC_CHANNEL_COUNT    9    /* 7 from CubeMX + VREFINT + MCU temp (adc.c user code) */

/* ADC1 scan order (adc.c / .ioc):
 *  [0] IN12 PC2  ADC_SW5  B2  quad     OUT0..OUT3
 *  [1] IN9  PB1  ADC_SW6  B1  quad     OUT4..OUT7
 *  [2] IN13 PC3  ADC_Sensors B17       OUT_Sensors (SEL0/SEL1 tied to GND)
 *  [3] IN5  PA5  ADC_IN1  spare 1 (J5 pin 10)
 *  [4] IN4  PA4  ADC_IN2  spare 2 (J5 pin 9)
 *  [5] IN2  PA2  ADC_IN3  spare 3 (J5 pin 8)
 *  [6] IN3  PA3  ADC_IN4  spare 4 (J5 pin 5)
 *  [7] VREFINT (ch17)  -> adcData.vref = VDDA in V
 *  [8] TEMPSENSOR (ch18) -> adcData.temperature = MCU temp in degC
 * SW1..SW4 are on ADC2 (see below).
 */
#define ADC_IDX_SW5      0
#define ADC_IDX_SW6      1
#define ADC_IDX_SENSORS  2
#define ADC_IDX_SPARE1   3
#define ADC_IDX_SPARE2   4
#define ADC_IDX_SPARE3   5
#define ADC_IDX_SPARE4   6
#define ADC_IDX_VREFINT  7
#define ADC_IDX_MCUTEMP  8

// ===== DMA BUFFERS =====


uint16_t adcBuffer[ADC_CHANNEL_COUNT];
uint8_t muxState=0;

// ===== FILTRO (configuravel) =====
#define ADC_FILTER_ENABLE    1u    /* 0 = sem filtro: adcData recebe o valor mais recente */
#define ADC_FILTER_WINDOW    3u    /* janela deslizante, em periodos de PWM (10 ms), 1..16 */
#define ADC_VREF_REJECT      1u    /* 1 = descarta o scan do ADC1 se o VREFINT sair da faixa */
#define ADC_VREF_TOLERANCE   10u   /* +- contagens em torno da referencia do VREFINT */

/* Saida usada pelo resto do firmware (adcData) quando o filtro esta ligado */
#define ADC_OUTPUT  adcFilt.median   /* adcFilt.median ou adcFilt.mean */

#if (ADC_FILTER_WINDOW < 1u) || (ADC_FILTER_WINDOW > 16u)
#error "ADC_FILTER_WINDOW must be 1..16"
#endif

/* ADC1: tudo junto para ler de uma vez no debugger (Live Watch: adcFilt) */
typedef struct
{
    uint16_t raw[ADC_CHANNEL_COUNT];     /* ultimo scan                                  */
    uint16_t mean[ADC_CHANNEL_COUNT];    /* media da janela                              */
    uint16_t median[ADC_CHANNEL_COUNT];  /* mediana da janela                            */
    uint8_t  nValid[ADC_CHANNEL_COUNT];  /* amostras validas na janela, por canal        */
    uint16_t vrefRef;                    /* referencia atual do VREFINT                  */
    uint32_t scans;                      /* scans recebidos                              */
    uint32_t vrefRejected;               /* scans descartados pelo VREFINT               */
} AdcFilterDebug_t;

volatile AdcFilterDebug_t adcFilt;

static uint16_t adcWindow[ADC_CHANNEL_COUNT][ADC_FILTER_WINDOW];
static uint8_t  adcWindowOk[ADC_CHANNEL_COUNT][ADC_FILTER_WINDOW];
static uint8_t  adcWindowPos = 0;
static uint16_t adcOut[ADC_CHANNEL_COUNT];   /* valores entregues a ADC_ProcessData */

static void ADC_FilterWindow(void);
static uint8_t ADC_VrefOk(uint16_t v) __attribute__((unused));   /* so usado com ADC_VREF_REJECT 1 */
static uint16_t adcVrefRef = 0;      /* referencia do VREFINT (media lenta dos scans bons) */
static uint8_t  adcVrefBadRun = 0;   /* scans seguidos fora da faixa */

static void ADC_SortU16(uint16_t *v, uint8_t n);
static uint16_t ADC_MedianOfSorted(const uint16_t *s, uint8_t n);

/* ===================================================================
 * ADC2: SW1..SW4, varias leituras por fase ligada (opcao 4 + 2)
 * ===================================================================
 * O TIM8 dispara o ADC2 a cada ADC_SW_TRIG_PERIOD_US (250 us), travado em fase
 * com o PWM (TIM3/TIM12 e TIM8 ligam juntos em AlignPwmTimers, mesmo tick de
 * 1 us). Os disparos caem em 200, 450, 700, 950 ... us de cada periodo de 10 ms.
 * Duty minimo para ter amostra valida: SW4 (rank 4) comeca em
 * 450 + 3 * 20 = 510 us e termina em 530 us -> CCR >= 530 (~5.3 %).
 * Cada amostra de cada SW so vale se a conversao dela:
 *   - comecou depois de ADC_SW_SETTLE_US (sense ja acomodado), e
 *   - terminou antes do CCR da saida (saida ainda ligada).
 * O resto (fase desligada, inicio da fase ligada) e descartado.
 * No fim de cada periodo de PWM, as amostras validas de cada SW viram um valor
 * (mediana ou media do periodo). Periodo sem amostra valida = 0 (nao medido).
 * A interrupcao so guarda as amostras: no fim do periodo ela troca de buffer
 * e avisa a tarefa adcSwTask, que calcula mediana, janela e adcData. Assim a
 * ISR fica curta e nenhum scan do ADC2 e sobrescrito no DMA (antes, o fecho
 * do periodo dentro da ISR atrasava o scan seguinte e ele se perdia).
 * Depois, opcionalmente, mediana/media de ADC_FILTER_WINDOW periodos.
 *
 * ADC2 scan order (adc.c, ADC2_UserInit):
 *  [0] IN8  PB0  ADC_SW1  U1  VN7000   OUT1_HIGHCURR    <- driver 4 (TIM3 CH3, PC8)
 *  [1] IN7  PA7  ADC_SW2  U5A VND7004  OUT3_HIGHCURR ch0 <- driver 0 (TIM3 CH1, PC6)
 *  [2] IN14 PC4  ADC_SW3  U2  VN7000   OUT2_HIGHCURR    <- driver 3 (TIM3 CH2, PC7)
 *  [3] IN6  PA6  ADC_SW4  U4A VND7004  OUT1_BUCK ch0    <- driver 2 (TIM12 CH1, PB14)
 * Mux em 0 = canal 0 de cada chip.
 */
/* Tempo de uma conversao, derivado do divisor do ADC (adc.h), arredondado
   para cima: (144 + 12) * 8 / 64 MHz = 19.5 -> 20 us em PCLK2/8 */
#define ADC_SW_CONV_TIME_US    ADC_CONVS_TIME_US(1UL)
#define ADC_SW_SCAN_US         (ADC2_CHANNEL_COUNT * ADC_SW_CONV_TIME_US)
#define ADC_SW_MAX_PER_CYCLE   (ADC_PWM_PERIOD_US / ADC_SW_TRIG_PERIOD_US)   /* 40 */
#define ADC_SW_TRIG_OFFSET_US  (ADC_SAMPLE_DELAY_US % ADC_SW_TRIG_PERIOD_US) /* 200 */
/* Tempo minimo desde que a saida liga ate a amostra do SW valer. Depende do
   filtro RC do sense na placa (10 k + C): com C grande, aumentar. */
#define ADC_SW_SETTLE_US       ADC_SAMPLE_DELAY_US

/* Valor do periodo: 1 = mediana das amostras validas, 0 = media */
#define ADC_SW_CYCLE_MEDIAN    1u

#if (ADC_PWM_PERIOD_US % ADC_SW_TRIG_PERIOD_US) != 0u
#error "ADC_SW_TRIG_PERIOD_US must divide ADC_PWM_PERIOD_US"
#endif
#if (ADC_SW_TRIG_PERIOD_US <= ADC_SW_SCAN_US)
#error "ADC_SW_TRIG_PERIOD_US must be longer than one ADC2 scan"
#endif
#if (ADC_CHANNEL_COUNT != ADC1_CHANNEL_COUNT)
#error "ADC1_CHANNEL_COUNT (adc.h, used for the ADC1 scan window) out of sync"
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

/* Live Watch: adcSw */
typedef struct
{
    uint16_t raw[ADC2_CHANNEL_COUNT];           /* ultimo scan cru do ADC2                       */
    uint16_t lastCycle[ADC2_CHANNEL_COUNT];     /* valor do ultimo periodo (0 = nao medido)      */
    uint16_t filtered[ADC2_CHANNEL_COUNT];      /* depois da janela entre periodos (-> adcData)  */
    uint8_t  validPerCycle[ADC2_CHANNEL_COUNT]; /* amostras validas no ultimo periodo            */
    uint16_t lastTrigUs;                        /* fase (us) do disparo do ultimo scan           */
    uint32_t scans;                             /* scans do ADC2                                 */
    uint32_t cycles;                            /* periodos de PWM fechados                      */
    uint32_t overruns;                          /* periodos descartados: tarefa ainda ocupada    */
} AdcSwDebug_t;

volatile AdcSwDebug_t adcSw;

/* Dois buffers de periodo: a ISR enche um, a tarefa processa o outro */
static uint16_t adcSwCycleBuf[2][ADC2_CHANNEL_COUNT][ADC_SW_MAX_PER_CYCLE];
static uint8_t  adcSwCycleN[2][ADC2_CHANNEL_COUNT];
static volatile uint8_t adcSwFill = 0u;      /* buffer que a ISR esta enchendo  */
static volatile uint8_t adcSwPending = 0u;   /* buffer pronto, tarefa nao leu   */
static uint16_t adcSwPrevTrig = 0xFFFFu;

#define ADC_SW_FLAG_CYCLE  0x0001u
static osThreadId_t adcSwTaskHandle;
static StaticTask_t adcSwTaskCb;
static uint32_t     adcSwTaskStack[256];
static void ADC_SW_Task(void *argument);

static uint16_t adcSwWin[ADC2_CHANNEL_COUNT][ADC_FILTER_WINDOW];
static uint8_t  adcSwWinOk[ADC2_CHANNEL_COUNT][ADC_FILTER_WINDOW];
static uint8_t  adcSwWinPos = 0;

static void ADC_SW_OnScan(void);
static void ADC_SW_EndCycleIsr(void);
static void ADC_SW_CloseCycle(uint8_t buf);
static void ADC_SW_Publish(void);


// ================= START ALL ADCs =================

void ADC_Manager_Start()
{
    /* Calibracao ADC */
   // HAL_ADCEx_Calibration_Start(&hadc1);

    /* Mux fixed at state 0 (SEL0=0, SEL1=0 -> channel 0 current) for now.
       gpio.c starts SEL0/SEL1 high (state 3), so force them low here. */
    muxState = 0;
    HAL_GPIO_WritePin(SEL0_GPIO_Port, SEL0_Pin, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(SEL1_GPIO_Port, SEL1_Pin, GPIO_PIN_RESET);

    /* ADC1: disparado pelo TIM3 CH4 (fase ligada dos PWMs) */
    HAL_ADC_Start_DMA(&hadc1,
                      (uint32_t*)adcBuffer,
                      ADC_CHANNEL_COUNT);

    /* ADC2: tarefa que fecha cada periodo (mediana, janela, adcData) */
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

    /* ADC2: SW1..SW4, disparado pelo TIM8 (configurado a mao em adc.c) */
    ADC2_UserInit();
    HAL_ADC_Start_DMA(&hadc2,
                      (uint32_t*)adcSwBuffer,
                      ADC2_CHANNEL_COUNT);

    /* TIM3 CH4 e TIM8 sao ligados em OutputManager_Init, junto com o
       alinhamento dos PWMs (AlignPwmTimers). */
}
void SetNextMuxState(void)
{   
    muxState=0;
    //muxState = (muxState + 1) % 4;

    switch(muxState)
    {
        case 0:
            HAL_GPIO_WritePin(SEL0_GPIO_Port, SEL0_Pin, GPIO_PIN_RESET);
            HAL_GPIO_WritePin(SEL1_GPIO_Port, SEL1_Pin, GPIO_PIN_RESET);
            break;

        case 1:
            HAL_GPIO_WritePin(SEL0_GPIO_Port, SEL0_Pin, GPIO_PIN_SET);
            HAL_GPIO_WritePin(SEL1_GPIO_Port, SEL1_Pin, GPIO_PIN_RESET);
            break;

        case 2:
            HAL_GPIO_WritePin(SEL0_GPIO_Port, SEL0_Pin, GPIO_PIN_RESET);
            HAL_GPIO_WritePin(SEL1_GPIO_Port, SEL1_Pin, GPIO_PIN_SET);
            break;

    	case 3:

    		HAL_GPIO_WritePin(SEL0_GPIO_Port, SEL0_Pin, GPIO_PIN_SET);
    		HAL_GPIO_WritePin(SEL1_GPIO_Port, SEL1_Pin, GPIO_PIN_SET);
    	break;

    }
}
// ================= DMA CALLBACK =================

void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)
{
    // Signal ADC task when DMA completes a sequence
   // osSemaphoreRelease(adcSemHandle);
    if (hadc->Instance == ADC2)
    {
        ADC_SW_OnScan();
        return;
    }
    if (hadc->Instance != ADC1)
        return;

    adcFilt.scans++;
    for (uint8_t ch = 0; ch < ADC_CHANNEL_COUNT; ch++)
        adcFilt.raw[ch] = adcBuffer[ch];

#if ADC_VREF_REJECT
    if (!ADC_VrefOk(adcBuffer[ADC_IDX_VREFINT]))
    {
        adcFilt.vrefRejected++;
        adcFilt.vrefRef = adcVrefRef;
        return;   /* scan perturbado: nao entra na janela, adcData fica como esta */
    }
    adcFilt.vrefRef = adcVrefRef;
#endif

    for (uint8_t ch = 0; ch < ADC_CHANNEL_COUNT; ch++)
    {
        adcWindow[ch][adcWindowPos]   = adcBuffer[ch];
        adcWindowOk[ch][adcWindowPos] = 1u;
    }
    if (++adcWindowPos >= ADC_FILTER_WINDOW)
        adcWindowPos = 0;

    ADC_FilterWindow();
	ADC_ProcessData(muxState);
	/* Quando o mux voltar a ciclar, trocar de estado aqui e descartar a
	   sequencia seguinte (assentamento). */
	//SetNextMuxState();   // mux cycling disabled for now: muxState stays 0

}

// ================= ADC2: SW1..SW4 =================

/* Chamado a cada scan do ADC2 (~5 kHz) */
static void ADC_SW_OnScan(void)
{
    adcSw.scans++;

    /* Fase do disparo deste scan no periodo de PWM. O DMA termina logo depois
       da ultima conversao; volta-se a duracao do scan e arredonda-se para a
       grade de disparos (offset + k * periodo). Tolera atraso de interrupcao
       de ate ~(ADC_SW_TRIG_PERIOD_US - ADC_SW_SCAN_US). */
    int32_t t = (int32_t)TIM3->CNT - (int32_t)ADC_SW_SCAN_US - (int32_t)ADC_SW_TRIG_OFFSET_US;
    while (t < 0)
        t += (int32_t)ADC_PWM_PERIOD_US;
    const uint16_t trig = (uint16_t)(((uint32_t)t / ADC_SW_TRIG_PERIOD_US) * ADC_SW_TRIG_PERIOD_US
                                     + ADC_SW_TRIG_OFFSET_US) % ADC_PWM_PERIOD_US;
    adcSw.lastTrigUs = trig;

    /* Novo periodo de PWM? (a fase voltou para tras) -> fecha o anterior */
    if ((adcSwPrevTrig != 0xFFFFu) && (trig < adcSwPrevTrig))
        ADC_SW_EndCycleIsr();
    adcSwPrevTrig = trig;

    const uint8_t f = adcSwFill;

    for (uint8_t ch = 0; ch < ADC2_CHANNEL_COUNT; ch++)
    {
        const uint16_t v = adcSwBuffer[ch];
        adcSw.raw[ch] = v;

        const uint32_t convStart = (uint32_t)trig + (uint32_t)ch * ADC_SW_CONV_TIME_US;
        const uint32_t convEnd   = convStart + ADC_SW_CONV_TIME_US;
        const uint32_t ccr       = *adcSwCcr[ch];

        if ((convStart >= ADC_SW_SETTLE_US) && (convEnd <= ccr) &&
            (adcSwCycleN[f][ch] < ADC_SW_MAX_PER_CYCLE))
        {
            adcSwCycleBuf[f][ch][adcSwCycleN[f][ch]++] = v;
        }
    }
}

/* ISR, fim de um periodo de PWM: entrega o buffer cheio a tarefa e passa a
   encher o outro. Se a tarefa ainda nao leu o anterior, este periodo e
   descartado (conta em adcSw.overruns) em vez de corromper o que ela le. */
static void ADC_SW_EndCycleIsr(void)
{
    const uint8_t f = adcSwFill;

    if (adcSwPending)
    {
        adcSw.overruns++;
    }
    else
    {
        adcSwFill = (uint8_t)(f ^ 1u);
        adcSwPending = 1u;
        (void)osThreadFlagsSet(adcSwTaskHandle, ADC_SW_FLAG_CYCLE);
    }

    for (uint8_t ch = 0; ch < ADC2_CHANNEL_COUNT; ch++)
        adcSwCycleN[adcSwFill][ch] = 0u;
}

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
        }
    }
}

/* Tarefa: um valor por SW a partir do buffer pronto, depois a janela */
static void ADC_SW_CloseCycle(uint8_t buf)
{
    adcSw.cycles++;

    for (uint8_t ch = 0; ch < ADC2_CHANNEL_COUNT; ch++)
    {
        uint16_t *const s = adcSwCycleBuf[buf][ch];
        const uint8_t n = adcSwCycleN[buf][ch];
        uint16_t value = 0u;

        if (n > 0u)
        {
#if ADC_SW_CYCLE_MEDIAN
            ADC_SortU16(s, n);
            value = ADC_MedianOfSorted(s, n);
#else
            uint32_t sum = 0u;
            for (uint8_t i = 0; i < n; i++)
                sum += s[i];
            value = (uint16_t)((sum + n / 2u) / n);
#endif
        }

        adcSw.validPerCycle[ch] = n;
        adcSw.lastCycle[ch] = value;
        adcSwWin[ch][adcSwWinPos]   = value;
        adcSwWinOk[ch][adcSwWinPos] = (n > 0u) ? 1u : 0u;
    }
    if (++adcSwWinPos >= ADC_FILTER_WINDOW)
        adcSwWinPos = 0;

    /* Janela entre periodos (so periodos com leitura valida) */
    for (uint8_t ch = 0; ch < ADC2_CHANNEL_COUNT; ch++)
    {
#if ADC_FILTER_ENABLE
        uint16_t sorted[ADC_FILTER_WINDOW];
        uint8_t  k = 0;
        uint32_t sum = 0;
        for (uint8_t i = 0; i < ADC_FILTER_WINDOW; i++)
        {
            if (adcSwWinOk[ch][i])
            {
                sorted[k++] = adcSwWin[ch][i];
                sum += adcSwWin[ch][i];
            }
        }
        if (k == 0u)
        {
            adcSw.filtered[ch] = 0u;
        }
        else if (&ADC_OUTPUT[0] == &adcFilt.mean[0])
        {
            adcSw.filtered[ch] = (uint16_t)((sum + k / 2u) / k);
        }
        else
        {
            ADC_SortU16(sorted, k);
            adcSw.filtered[ch] = ADC_MedianOfSorted(sorted, k);
        }
#else
        adcSw.filtered[ch] = adcSw.lastCycle[ch];
#endif
    }

    ADC_SW_Publish();
}

/* SW1..SW4 -> adcData (campo depende do estado do mux, como antes) */
static void ADC_SW_Publish(void)
{
    const uint16_t sw1 = adcSw.filtered[0];
    const uint16_t sw2 = adcSw.filtered[1];
    const uint16_t sw3 = adcSw.filtered[2];
    const uint16_t sw4 = adcSw.filtered[3];

    switch (muxState)
    {
        case 0:
        case 1:
            adcData.smartswitch1_current[muxState] = sw1;
            adcData.smartswitch2_current[muxState] = sw2;
            adcData.smartswitch3_current[muxState] = sw3;
            adcData.smartswitch4_current[muxState] = sw4;
            break;

        case 2:
            adcData.smartswitch1_voltage = sw1;
            adcData.smartswitch2_voltage = sw2;
            adcData.smartswitch3_voltage = sw3;
            adcData.smartswitch4_voltage = sw4;
            break;

        case 3:
            adcData.smartswitch1_temp = sw1;
            adcData.smartswitch2_temp = sw2;
            adcData.smartswitch3_temp = sw3;
            adcData.smartswitch4_temp = sw4;
            break;

        default:
            break;
    }
}

// ================= FILTRO =================

/* VREFINT dentro da faixa da referencia?
   - A referencia parte do valor de fabrica (VREFINT_CAL, medido com
     VDDA = 3.3 V) e acompanha devagar os scans bons.
   - Reancora so se VDDA mudou de verdade: ADC_VREF_REANCHOR_RUN scans
     seguidos fora da referencia, todos coerentes entre si (+-tolerancia) e
     dentro da faixa plausivel de VDDA (3.0..3.6 V). Antes, reancorava no
     8o valor qualquer, inclusive num glitch (0x800, 0x3FF), e passava a
     rejeitar os scans bons. */
#define ADC_VREF_VDDA_MIN_MV     3000u
#define ADC_VREF_VDDA_MAX_MV     3600u
#define ADC_VREF_REANCHOR_RUN    8u

static uint16_t adcVrefCand = 0;     /* candidato a nova referencia */

static uint8_t ADC_VrefOk(uint16_t v)
{
    /* Faixa plausivel do codigo do VREFINT: cal * 3300 / VDDA */
    const uint32_t cal = (uint32_t)(*VREFINT_CAL_ADDR);
    const uint32_t vMin = (cal * VREFINT_CAL_VREF) / ADC_VREF_VDDA_MAX_MV;
    const uint32_t vMax = (cal * VREFINT_CAL_VREF) / ADC_VREF_VDDA_MIN_MV;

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
        adcVrefCand = v;      /* novo nivel candidato */
        adcVrefBadRun = 1u;
        return 0u;
    }
    if (++adcVrefBadRun >= ADC_VREF_REANCHOR_RUN)
    {
        adcVrefRef = adcVrefCand;
        adcVrefBadRun = 0u;
    }
    return 0u;
}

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

static uint16_t ADC_MedianOfSorted(const uint16_t *s, uint8_t n)
{
    if (n == 0u)
        return 0u;
    if (n & 1u)
        return s[n / 2u];
    return (uint16_t)(((uint32_t)s[n / 2u - 1u] + s[n / 2u] + 1u) / 2u);
}

/* ADC1: media e mediana das amostras validas da janela deslizante */
static void ADC_FilterWindow(void)
{
    uint16_t sorted[ADC_FILTER_WINDOW];

    for (uint8_t ch = 0; ch < ADC_CHANNEL_COUNT; ch++)
    {
        uint8_t  k = 0;
        uint32_t sum = 0;
        for (uint8_t i = 0; i < ADC_FILTER_WINDOW; i++)
        {
            if (adcWindowOk[ch][i])
            {
                sorted[k++] = adcWindow[ch][i];
                sum += adcWindow[ch][i];
            }
        }

        if (k == 0u)
        {
            adcFilt.mean[ch]   = 0u;
            adcFilt.median[ch] = 0u;
        }
        else
        {
            adcFilt.mean[ch] = (uint16_t)((sum + k / 2u) / k);
            ADC_SortU16(sorted, k);
            adcFilt.median[ch] = ADC_MedianOfSorted(sorted, k);
        }
        adcFilt.nValid[ch] = k;

#if ADC_FILTER_ENABLE
        adcOut[ch] = ADC_OUTPUT[ch];
#else
        adcOut[ch] = adcFilt.raw[ch];
#endif
    }
}


// ================= RAW TO VOLTAGE =================

float ADC_RawToVoltage(uint16_t raw)
{
    return (3.3f * raw) / 4095.0f;   // 12-bit ADC
}


// ================= ADC PROCESSING TASK =================







//map the signals to proper variables (ADC1 channels; SW1..SW4 come from ADC2)
void ADC_ProcessData(uint8_t muxState)
{
    /* VDDA from VREFINT (factory cal at 3.3 V), then MCU temp compensated by VDDA */
    uint16_t vrefRaw = adcOut[ADC_IDX_VREFINT];
    if (vrefRaw != 0u)
    {
        uint32_t vdda_mV = __LL_ADC_CALC_VREFANALOG_VOLTAGE(vrefRaw, LL_ADC_RESOLUTION_12B);
        adcData.vref = (float)vdda_mV / 1000.0f;
        adcData.temperature = (float)__LL_ADC_CALC_TEMPERATURE(vdda_mV, adcOut[ADC_IDX_MCUTEMP], LL_ADC_RESOLUTION_12B);
    }

    /* Spares do not depend on the mux */
    adcData.analogSpare1 = ADC_RawToVoltage(adcOut[ADC_IDX_SPARE1]);
    adcData.analogSpare2 = ADC_RawToVoltage(adcOut[ADC_IDX_SPARE2]);
    adcData.analogSpare3 = ADC_RawToVoltage(adcOut[ADC_IDX_SPARE3]);
    adcData.analogSpare4 = ADC_RawToVoltage(adcOut[ADC_IDX_SPARE4]);

    if (muxState > 3u)
        return;

    adcData.smartswitch5[muxState] = adcOut[ADC_IDX_SW5];
    adcData.smartswitch6[muxState] = adcOut[ADC_IDX_SW6];

    /* B17 has SEL0/SEL1 tied to GND: its MultiSense is always channel 0 current */
    adcData.sensorCurrent = adcOut[ADC_IDX_SENSORS];
}



