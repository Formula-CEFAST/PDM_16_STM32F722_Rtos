/*
 * output_control.c
 *
 *  Created on: Jan 26, 2026
 *      Author: diogo
 */

#include "tim.h"
#include "app_data.h"
#include "output_control.h"
#include "Uart/output_test.h"
#include "Uart/current_sim.h"
#include "output_logic.h"
#include "output_protection.h"
#include "Adc/adc_manager.h"
#include "Config/config_store.h"
#include "Can/pdm_messages.h"


#define SOFTSTART_STEP_PERCENT 1u
#define CAN_SOFTSTART_RAMP_MS 1000u

static uint32_t canSoftStartStartTick[MAX_INDICE_DRIVERS] = {0u};
static bool canSoftStartActive[MAX_INDICE_DRIVERS] = {false};

// ================= INIT =================

/* O ADC1 le uma vez a cada 10 ms. Com periodos multiplos de 5 ms, os pulsos caem sempre nos mesmos
   lugares, fora da leitura. Outro periodo aceito em PdmConfig_Check precisa passar por esta conta. */
#if (ADC_PWM_PERIOD_US % SERVO_MIN_PERIOD_US) != 0u
#error "O periodo minimo dos servos tem de dividir o periodo das saidas"
#endif
#if (SERVO_PHASE_US <= ADC1_WIN_END_US) || \
    ((SERVO_PHASE_US + CONFIG_PULSE_MAX_US) >= (SERVO_MIN_PERIOD_US + ADC1_WIN_START_US))
#error "SERVO_PHASE_US poe uma borda dos servos dentro da leitura do ADC1"
#endif

/* Trecho do periodo das saidas em que nenhum pulso esta em alto, em qualquer dos periodos aceitos. */
#define SERVO_QUIET_START_US (SERVO_PHASE_US + CONFIG_PULSE_MAX_US + 100u)
#define SERVO_QUIET_END_US   (SERVO_PHASE_US + SERVO_MIN_PERIOD_US - 500u)

/* Troca o periodo e poe o contador no lugar: o pulso comeca SERVO_PHASE_US depois das saidas.
   Chame com as interrupcoes paradas. */
static void SetServoPeriod(TIM_TypeDef *timer, uint8_t period_ms)
{
    const uint32_t period = period_ms * 1000u;

    timer->ARR = period - 1u;
    timer->CNT = (TIM3->CNT + period - SERVO_PHASE_US) % period;
}

/* Com a PDM rodando: espera o fim dos pulsos, para nao cortar nenhum ao meio (menos de 10 ms).
   O limite de voltas so evita uma trava se o TIM3 estiver parado. */
static void ChangeServoPeriods(void)
{
    for (uint32_t turns = 0u; turns < 200000u; ++turns)
    {
        const uint32_t now = TIM3->CNT;
        if (now >= SERVO_QUIET_START_US && now < SERVO_QUIET_END_US)
            break;
    }
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    SetServoPeriod(TIM2, pdmConfig.servo_period_ms);
    SetServoPeriod(TIM4, pdmConfig.esc_period_ms);
    __set_PRIMASK(primask);
}

/* Reinicia todos os timers de PWM no mesmo instante: as saidas ligam juntas e os disparos
   dos ADCs e os servos ficam sempre na mesma posicao do periodo. */
static void AlignPwmTimers(void)
{
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();

    TIM3->CR1  &= ~TIM_CR1_CEN;
    TIM12->CR1 &= ~TIM_CR1_CEN;
    TIM8->CR1  &= ~TIM_CR1_CEN;
    TIM2->CR1  &= ~TIM_CR1_CEN;
    TIM4->CR1  &= ~TIM_CR1_CEN;

    /* TIM8 dispara o ADC2 a cada 250 us */
    TIM8->ARR   = ADC_SW_TRIG_PERIOD_US - 1u;

    TIM3->EGR   = TIM_EGR_UG;
    TIM12->EGR  = TIM_EGR_UG;
    TIM8->EGR   = TIM_EGR_UG;
    TIM2->EGR   = TIM_EGR_UG;
    TIM4->EGR   = TIM_EGR_UG;

    /* Disparos do ADC2 em 200, 450, 700 ... us de cada periodo */
    TIM8->CNT   = ADC_SW_TRIG_PERIOD_US - (ADC_SAMPLE_DELAY_US % ADC_SW_TRIG_PERIOD_US);

    SetServoPeriod(TIM2, pdmConfig.servo_period_ms);
    SetServoPeriod(TIM4, pdmConfig.esc_period_ms);

    TIM3->CR1  |= TIM_CR1_CEN;
    TIM12->CR1 |= TIM_CR1_CEN;
    TIM8->CR1  |= TIM_CR1_CEN;
    TIM2->CR1  |= TIM_CR1_CEN;
    TIM4->CR1  |= TIM_CR1_CEN;

    __set_PRIMASK(primask);
}

/* Se a saida fosse desligar no meio do scan do ADC1, empurra o desligar para a borda
   mais proxima da janela. 0 (desligada) fica 0. */
static uint32_t ClampPwmOutsideAdcWindow(uint32_t pw)
{
    if ((pw > ADC1_WIN_START_US) && (pw < ADC1_WIN_END_US))
    {
        pw = (pw < ((ADC1_WIN_START_US + ADC1_WIN_END_US) / 2u))
             ? ADC1_WIN_START_US : ADC1_WIN_END_US;
    }
    return pw;
}

/* Como cada saida de pdmConfig chega ao codigo: channel indexa genericPWMDuty e canOutStatus,
   driver indexa driver_CfgParam. */
static const struct { uint8_t channel; uint8_t driver; } outputMap[OUT_FIRST_ALWAYS_ON] =
{
    [OUT_PC7]        = { 2u, 3u },
    [OUT_PC6]        = { 3u, 0u },
    [OUT_PB14]       = { 4u, 2u },
    [OUT_PC8]        = { 5u, 4u },
    [OUT_ALTERNATOR] = { 7u, MAX_INDICE_DRIVERS },     /* rele, sem driver */
};
static const struct { GPIO_TypeDef *port; uint16_t pin; } alwaysOnPins[OUT_COUNT - OUT_FIRST_ALWAYS_ON] =
{
    [OUT_ON_B13 - OUT_FIRST_ALWAYS_ON] = { AlwaysOn_GPIO_Port,    AlwaysOn_Pin },
    [OUT_ON_A8  - OUT_FIRST_ALWAYS_ON] = { AlwaysOnA8_GPIO_Port,  AlwaysOnA8_Pin },
    [OUT_ON_A9  - OUT_FIRST_ALWAYS_ON] = { AlwaysOnA9_GPIO_Port,  AlwaysOnA9_Pin },
    [OUT_ON_A10 - OUT_FIRST_ALWAYS_ON] = { AlwaysOnA10_GPIO_Port, AlwaysOnA10_Pin },
    [OUT_ON_C11 - OUT_FIRST_ALWAYS_ON] = { AlwaysOnC11_GPIO_Port, AlwaysOnC11_Pin },
    [OUT_ON_C9  - OUT_FIRST_ALWAYS_ON] = { AlwaysOnC9_GPIO_Port,  AlwaysOnC9_Pin },
};
static uint8_t onDuty[MAX_INDICE_DRIVERS];             /* por channel */

static void UpdateAlwaysOn(void)
{
    for (uint32_t i = OUT_FIRST_ALWAYS_ON; i < OUT_COUNT; ++i)
    {
        HAL_GPIO_WritePin(alwaysOnPins[i - OUT_FIRST_ALWAYS_ON].port, alwaysOnPins[i - OUT_FIRST_ALWAYS_ON].pin,
                          OutputLogic_IsOn((Config_OutputId)i) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    }
}

void Outputs_LoadConfig(void)
{
    (void)ConfigStore_Load(&pdmConfig);        /* sem nada gravado, fica o padrao */
    UpdateAlwaysOn();
}

void Outputs_ApplyConfig(const PdmConfig *newConfig)
{
    const bool newPeriods = pdmConfig.servo_period_ms != newConfig->servo_period_ms ||
                            pdmConfig.esc_period_ms != newConfig->esc_period_ms;

    taskENTER_CRITICAL();              /* a interrupcao da CAN le pdmConfig */
    pdmConfig = *newConfig;
    OutputLogic_Reset();
    taskEXIT_CRITICAL();

    for (uint32_t i = 0u; i < OUT_FIRST_ALWAYS_ON; ++i)
    {
        const Config_Output *config = &pdmConfig.outputs[i];
        const uint8_t channel = outputMap[i].channel;

        onDuty[channel] = config->on_duty;
        driver_CfgParam[channel].soft_start = config->soft_start;   /* a rampa usa o channel */
    }
    OutputProtection_LoadConfig(&pdmConfig);
    if (newPeriods)
        ChangeServoPeriods();
}

/* Preenche genericPWMDuty (duty) e canOutStatus (logica) com o que chegou pela CAN. */
static void UpdateCommands(void)
{
    (void)OutputLogic_GetDuty(pdmConfig.servo_input, &genericPWMDuty[0]);
    (void)OutputLogic_GetDuty(pdmConfig.esc_input, &genericPWMDuty[1]);

    for (uint32_t i = 0u; i < OUT_FIRST_ALWAYS_ON; ++i)
    {
        const uint8_t channel = outputMap[i].channel;
        const bool on = OutputLogic_IsOn((Config_OutputId)i);

        if (i == OUT_ALTERNATOR)
        {
            genericPWMDuty[channel] = on ? 1u : 0u;
            continue;
        }
        (void)OutputLogic_GetDuty(pdmConfig.outputs[i].duty_input, &genericPWMDuty[channel]);
        canOutStatus[channel] = on ? 1u : 0u;
    }
    UpdateAlwaysOn();
}

void OutputManager_Init(void)
{
    static PdmConfig config;
    config = pdmConfig;                /* ja lida por Outputs_LoadConfig */
    Outputs_ApplyConfig(&config);

    for (uint8_t i = 0u; i < MAX_INDICE_DRIVERS; ++i)
    {
        if (!driver_CfgParam[i].output_enable)
            continue;

        if (driver_CfgParam[i].TIM_Handle != NULL)
        {
            HAL_TIM_PWM_Start(driver_CfgParam[i].TIM_Handle,
                              driver_CfgParam[i].TIM_Channel);
        }
    }
    /* TIM3 CH4 dispara o ADC1; depois alinha todos os PWMs */
    HAL_TIM_PWM_Start(&htim3, TIM_CHANNEL_4);
    AlignPwmTimers();

    	Actuator_SelfCheck_Start(0);


}
static uint32_t DutyPercentToPwm(uint8_t duty_percent)
{
    if (duty_percent == 0u)
        return 0u;

    if (duty_percent > 100u)
        duty_percent = 100u;

    return 0u + ((uint32_t)(duty_percent - 1u) * (9999u)) / 99;
}
static uint8_t RampPercent(uint8_t current, uint8_t target)
{
    if (current < target)
    {
        uint8_t next = (uint8_t)(current + SOFTSTART_STEP_PERCENT);
        return (next > target) ? target : next;
    }

    return target;
}

static uint8_t SelfCheckRampPercent(const driver_CfgType *driver)
{
    uint8_t target = driver->self_check_drive_percent;
    uint32_t ramp_ms_total = driver->self_check_ramp_ms;

    if (target == 0u)
        return 0u;

    if (ramp_ms_total == 0u)
        return target;

    uint32_t elapsed = xTaskGetTickCount() - driver->self_check_start_tick;
    if (elapsed >= pdMS_TO_TICKS(ramp_ms_total))
        return target;

    uint32_t ramp_ms = elapsed * 1000u / configTICK_RATE_HZ;
    uint32_t ramp_percent = (uint32_t)target * ramp_ms / ramp_ms_total;

    if (ramp_percent > target)
        ramp_percent = target;

    return (uint8_t)ramp_percent;
}

static uint8_t CanSoftStartPercent(uint8_t ch, driver_CfgType *driver, uint8_t can_cmd)
{
    if (can_cmd == 0u)
    {
        canSoftStartActive[ch] = false;
        driver->current_duty = 0u;
        return 0u;
    }

    if (!driver->soft_start)
    {
        driver->current_duty = 100u;
        canSoftStartActive[ch] = false;
        return 100u;
    }

    if (!canSoftStartActive[ch])
    {
        canSoftStartActive[ch] = true;
        canSoftStartStartTick[ch] = xTaskGetTickCount();
        driver->current_duty = 0u;
    }

    uint32_t elapsed_ticks = xTaskGetTickCount() - canSoftStartStartTick[ch];
    uint32_t ramp_ticks = pdMS_TO_TICKS(CAN_SOFTSTART_RAMP_MS);

    if (ramp_ticks == 0u)
    {
        driver->current_duty = 100u;
        canSoftStartActive[ch] = false;
        return 100u;
    }

    if (elapsed_ticks >= ramp_ticks)
    {
        /* Rampa terminada: fica em 100% ate a CAN desligar a saida. */
        driver->current_duty = 100u;
        return 100u;
    }

    uint32_t percent = (100u * elapsed_ticks) / ramp_ticks;
    if (percent > 100u)
        percent = 100u;

    driver->current_duty = (uint8_t)percent;
    return (uint8_t)percent;
}

static uint32_t GetCanSoftStartPwm(driver_CfgType *driver, uint8_t can_cmd)
{
    uint8_t duty_percent = CanSoftStartPercent((uint8_t)(driver - driver_CfgParam), driver, can_cmd);
    return DutyPercentToPwm(duty_percent);
}

uint16_t GetOutputPWM(uint8_t ch)
{
    if (ch >= MAX_INDICE_DRIVERS)
        return 0u;

    // Modo de teste: o painel manda nesta saida. O soft start continua valendo.
    uint8_t testDuty;
    if (OutputTest_GetDuty(ch, &testDuty))
    {
        const uint8_t ramp = CanSoftStartPercent(ch, &driver_CfgParam[ch], testDuty);
        driver_CfgParam[ch].current_duty = (testDuty < ramp) ? testDuty : ramp;
        return (uint16_t)DutyPercentToPwm(driver_CfgParam[ch].current_duty);
    }

    // If CAN output is on, use CAN soft start and ignore generic PWM
    if (canOutStatus[ch])
    {
        const uint8_t ramp = CanSoftStartPercent(ch, &driver_CfgParam[ch], canOutStatus[ch]);
        driver_CfgParam[ch].current_duty = (onDuty[ch] < ramp) ? onDuty[ch] : ramp;
        return (uint16_t)DutyPercentToPwm(driver_CfgParam[ch].current_duty);
    }

    // CAN desligada: a proxima vez que ela ligar a saida faz a rampa de novo
    canSoftStartActive[ch] = false;

    // If CAN is off, use generic PWM if in that mode
    if (outputMode[ch] == OUTPUT_MODE_GENERIC_PWM)
    {
        driver_CfgParam[ch].current_duty = genericPWMDuty[ch];
        return (uint16_t)DutyPercentToPwm(genericPWMDuty[ch]);
    }

    return (uint16_t)GetCanSoftStartPwm(&driver_CfgParam[ch], canOutStatus[ch]);
}

static void ReadCurrents(void)
{
    uint16_t value[ADC2_CHANNEL_COUNT];
    uint8_t samples[ADC2_CHANNEL_COUNT];
    const uint32_t periods = ADC_GetSwPeriod(value, samples);
#ifdef PDM_CORRENTE_SIMULADA
    CurrentSim_Apply(value);
#endif

    _Static_assert(ADC2_CHANNEL_COUNT == PROTECTION_SENSES, "SW1 a SW4");
    OutputProtection_NewReadings(periods, value, samples, HAL_GetTick());
}

/* Aplica a protecao de sobrecorrente: devolve o PWM pedido, ou 0 com a saida cortada. */
static uint32_t Protect(uint8_t driver, uint32_t pwm)
{
    for (uint32_t i = 0u; i < PROTECTED_OUTPUTS; ++i)
    {
        if (outputMap[i].driver != driver)
            continue;

        const Config_OutputId output = (Config_OutputId)i;
        const bool readable = __HAL_TIM_GET_COMPARE(driver_CfgParam[driver].TIM_Handle,
                                                    driver_CfgParam[driver].TIM_Channel) >= ADC1_WIN_END_US;
        if (OutputProtection_Update(output, pwm > 0u, readable))
        {
            canSoftStartActive[outputMap[i].channel] = false;      /* religa pela rampa */
            return 0u;
        }
        return OutputProtection_IsCut(output) ? 0u : pwm;
    }
    return pwm;
}

void Outputs_Update(void)
{
    uint32_t PW;

    ReadCurrents();

    for (uint8_t i = 0u; i < MAX_INDICE_DRIVERS; ++i)
    {
        if (!driver_CfgParam[i].output_enable)
            continue;

        if (driver_CfgParam[i].self_check_running)
        {
            PW = DutyPercentToPwm(SelfCheckRampPercent(&driver_CfgParam[i]));
        }
        else if (driver_CfgParam[i].force_zero)
        {
            PW = 0u;
        }
        else
        {
            PW = GetOutputPWM(driver_CfgParam[i].generic_pwm_index);
        }
        PW = Protect(i, PW);

        if (driver_CfgParam[i].TIM_Handle != NULL)
        {
            __HAL_TIM_SET_COMPARE(driver_CfgParam[i].TIM_Handle,
                                  driver_CfgParam[i].TIM_Channel,
                                  ClampPwmOutsideAdcWindow(PW));
        }

        if (i == 2u)
        {
            HAL_GPIO_WritePin(BUCK_2_GPIO_Port,
                              BUCK_2_Pin,
                              (PW > 0u) ? GPIO_PIN_SET : GPIO_PIN_RESET);
        }
    }
    ADC_AllowSelector(OutputProtection_CanPause());
}

bool Actuator_SelfCheck_Start(uint8_t idx)
{
    if (idx >= MAX_INDICE_DRIVERS)
        return false;

    driver_CfgType *drv = &driver_CfgParam[idx];

    if (!drv->self_check_enabled)
        return true;

    drv->self_check_running = true;
    drv->self_check_done = false;
    drv->self_check_result = false;
    drv->self_check_start_tick = xTaskGetTickCount();
    drv->self_check_pressure_start = megacan13_bar;
    drv->self_check_current_start = drv->current_sensor_value ? *drv->current_sensor_value : 0.0f;

    return true;
}

void Actuator_SelfCheck_Service(void)
{
    for (uint8_t i = 0u; i < MAX_INDICE_DRIVERS; ++i)
    {
        driver_CfgType *drv = &driver_CfgParam[i];

        if (!drv->self_check_running)
            continue;

        uint32_t elapsed = xTaskGetTickCount() - drv->self_check_start_tick;
        uint32_t ramp_ticks = pdMS_TO_TICKS(drv->self_check_ramp_ms);
        uint32_t hold_ticks = pdMS_TO_TICKS(drv->self_check_hold_ms);

        if (elapsed < ramp_ticks)
            continue;

        if (elapsed < (ramp_ticks + hold_ticks))
            continue;

        float new_pressure = megacan13_bar;
        float new_current = drv->current_sensor_value ? *drv->current_sensor_value : 0.0f;

        bool pressure_ok = (new_pressure >= drv->self_check_pressure_threshold) &&
                           ((new_pressure - drv->self_check_pressure_start) > 0.0f);

        bool current_ok = true;
        if (drv->self_check_current_threshold < 65535.0f)
        {
            current_ok = (new_current >= drv->self_check_current_threshold);
        }

        drv->self_check_result = pressure_ok && current_ok;
        drv->self_check_done = true;
        drv->self_check_running = false;

        if (!drv->self_check_result)
        {
            drv->error_flag = true;
        }
    }
}
uint8_t Outputs_GetPins(void)
{
    uint8_t on = 0u;

    if (__HAL_TIM_GET_COMPARE(&htim3, TIM_CHANNEL_2) != 0u)  on |= PDM_ON_PC7;
    if (__HAL_TIM_GET_COMPARE(&htim3, TIM_CHANNEL_1) != 0u)  on |= PDM_ON_PC6;
    if (__HAL_TIM_GET_COMPARE(&htim12, TIM_CHANNEL_1) != 0u) on |= PDM_ON_PB14;
    if (__HAL_TIM_GET_COMPARE(&htim3, TIM_CHANNEL_3) != 0u)  on |= PDM_ON_PC8;
    if ((BUCK_2_GPIO_Port->ODR & BUCK_2_Pin) != 0u)          on |= PDM_ON_PB12;
    if (__HAL_TIM_GET_COMPARE(&htim12, TIM_CHANNEL_2) != 0u) on |= PDM_ON_PB15;
    if ((Alternator_Relay_GPIO_Port->ODR & Alternator_Relay_Pin) != 0u) on |= PDM_ON_PC12;
    return on;
}

// ================= OUTPUT TASK =================


void OutputTask(void *argument)
{
    UpdateCommands();
    Actuator_SelfCheck_Service();
	Outputs_Update();




}
