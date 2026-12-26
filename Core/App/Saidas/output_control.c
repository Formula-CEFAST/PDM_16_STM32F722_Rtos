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
#include "output_logic.h"
#include "Config/config_store.h"


// ===== PWM LIMIT =====

#define PWM_MAX 1000   // adjust to your ARR value
#define OC_MARGIN_HIGH   1.1f   // +10%
#define OC_MARGIN_LOW    0.9f   // -10%
#define PWM_RETRY_DUTY   (100 - 1)
#define SOFTSTART_STEP_PERCENT 1u
#define CAN_SOFTSTART_RAMP_MS 1000u

static uint32_t canSoftStartStartTick[MAX_INDICE_DRIVERS] = {0u};
static bool canSoftStartActive[MAX_INDICE_DRIVERS] = {false};

// ================= INIT =================

#if (SERVO_PERIOD_US != 2u * ADC_PWM_PERIOD_US)
#error "Servo period must be 2x the output PWM period to stay phase-locked"
#endif
#if (SERVO_PHASE_US <= ADC1_WIN_END_US) || \
    ((SERVO_PHASE_US + SERVO_MAX_PULSE_US) >= (ADC_PWM_PERIOD_US + ADC1_WIN_START_US))
#error "SERVO_PHASE_US puts a servo edge inside the ADC1 scan window"
#endif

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

    /* Pulso dos servos comeca aos 1000 us */
    TIM2->CNT   = SERVO_PERIOD_US - SERVO_PHASE_US;
    TIM4->CNT   = SERVO_PERIOD_US - SERVO_PHASE_US;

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
        if (outputMap[i].driver < MAX_INDICE_DRIVERS)
        {
            driver_CfgType *driver = &driver_CfgParam[outputMap[i].driver];
            driver->max_current = config->max_current;
            driver->max_retry_count = config->max_retry;
            driver->timer_wait_overcurrent = config->retry_delay_ms;
            driver->max_time_overcurrent = config->max_time_overcurrent;
        }
    }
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

uint32_t GetDriverPWM(driver_CfgType *driver, uint32_t desired_pwm)
{
  /* if(driver->state_retry == RETRY_FAIL)
        return 0;

    if(driver->state_retry == RETRY_TRYING)
        return PWM_RETRY_DUTY;

    if(driver->state_retry == RETRY_WAIT)
        return desired_pwm;
*/
    // NORMAL
    return desired_pwm;
}
// NO overcurrent control just simple on and off
void Outputs_Update(void)
{
    uint32_t PW;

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
            PW = GetDriverPWM(&driver_CfgParam[i],
                              GetOutputPWM(driver_CfgParam[i].generic_pwm_index));
        }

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
// ================= OUTPUT TASK =================


void OverCurrentCheck(driver_CfgType *driver)
{
    float current = *driver->current_sensor_value;

    // Detecta overcurrent SEM bloquear por estado
    if(driver->on && current > driver->max_current * OC_MARGIN_HIGH)
    {
        if(driver->state_retry == RETRY_IDLE ||
           driver->state_retry == RETRY_TRYING)
        {
            driver->overcurrent_tick = xTaskGetTickCount();
            driver->state_retry = RETRY_WAIT;
        }
    }

    // Cancela espera se corrente voltou ao normal
    if(driver->state_retry == RETRY_WAIT &&
       current < driver->max_current * OC_MARGIN_LOW)
    {
        driver->state_retry = RETRY_IDLE;
        driver->retry_count = 0;
    }
}
void retryDriver(driver_CfgType *driver)
{
    __HAL_TIM_SET_COMPARE(driver->TIM_Handle,
                          driver->TIM_Channel,
                          PWM_RETRY_DUTY);

    driver->on = true;
}

//checa se ja passou mais do que o tempo de overcurrent
void RetryCheck(driver_CfgType *driver)
{
    // Confirma overcurrent após tempo mínimo
    if(driver->state_retry == RETRY_WAIT)
    {
        if(xTaskGetTickCount() - driver->overcurrent_tick >
           pdMS_TO_TICKS(driver->max_time_overcurrent))
        {
            // Desliga driver
            __HAL_TIM_SET_COMPARE(driver->TIM_Handle,
                                  driver->TIM_Channel,
                                  0);
                                    for (uint8_t i = 0u; i < 8u; ++i)
                                        outputMode[i] = OUTPUT_MODE_GENERIC_PWM;


            driver->on = false;

            driver->retry_tick = xTaskGetTickCount();
            driver->state_retry = RETRY_TRYING;
        }
    }

    // Loop de retry
    if(driver->state_retry == RETRY_TRYING)
    {
        if(xTaskGetTickCount() - driver->retry_tick >
           pdMS_TO_TICKS(driver->timer_wait_overcurrent))
        {
            if(driver->retry_count < driver->max_retry_count)
            {
                driver->retry_count++;

                retryDriver(driver);

                // Reinicia timer de retry (fica em TRYING)
                driver->retry_tick = xTaskGetTickCount();
            }
            else
            {
                driver->state_retry = RETRY_FAIL;
            }
        }
    }
}
void OutputTask(void *argument)
{
    UpdateCommands();
    Actuator_SelfCheck_Service();
	Outputs_Update();




}
