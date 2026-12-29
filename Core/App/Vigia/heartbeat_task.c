/*
 * heartbeat_task.c
 *
 * Confere as tarefas e envia as mensagens da PDM pela CAN. Tem a maior prioridade, para rodar mesmo
 * com outra tarefa presa em um laco. Nada aqui espera.
 */

#include "heartbeat.h"
#include "version.h"
#include "app_data.h"
#include "Adc/adc_manager.h"
#include "Can/can_tx.h"
#include "Can/pdm_messages.h"
#include "Saidas/output_control.h"
#include "Saidas/output_protection.h"
#include "Uart/can_test.h"
#include "Uart/current_sim.h"
#include "Uart/uart_link.h"
#include "main.h"
#include "cmsis_os.h"

_Static_assert(PDM_MESSAGE_OUTPUTS == PROTECTED_OUTPUTS, "PC7 a PC8");

static void SendStatus(uint8_t stoppedTasks)
{
    static CanTx_Slot slot;
    static uint8_t counter;
    Pdm_Status status = {
        .counter = counter++, .outputsOn = Outputs_GetPins(), .stoppedTasks = stoppedTasks,
        .major = PDM_VERSION_MAJOR, .minor = PDM_VERSION_MINOR,
    };
    uint16_t unused1, unused2;
    uint8_t data[8];

    for (uint32_t i = 0u; i < PROTECTED_OUTPUTS; ++i)
        status.overcurrent[i] = (uint8_t)outputProtection[i].state;
    ADC_GetDiagnostics(&status.shortToVbat, &unused1, &unused2);
#ifdef PDM_CAN_LOOPBACK
    status.shortToVbat |= CanTest_FakeShorts();
#endif
    PdmMessages_Status(&status, data);
    CanTx_Send(&slot, PDM_CAN_STATUS_ID, data);
    CanTx_SetState(slot.state);
}

#if PDM_CAN_SEND_CURRENTS
static void SendCurrents(void)
{
    static CanTx_Slot slot;
    /* PC7 = SW3, PC6 = SW2, PB14 = SW4, PC8 = SW1, do esquematico */
    static const uint8_t sense[PDM_MESSAGE_OUTPUTS] = { 2u, 1u, 3u, 0u };
    uint16_t counts[4] = {
        (uint16_t)adcData.smartswitch1_current[0], (uint16_t)adcData.smartswitch2_current[0],
        (uint16_t)adcData.smartswitch3_current[0], (uint16_t)adcData.smartswitch4_current[0],
    };
    uint16_t deciAmps[PDM_MESSAGE_OUTPUTS];
    uint8_t data[8];

#ifdef PDM_CORRENTE_SIMULADA
    CurrentSim_Apply(counts);
#endif
    for (uint32_t i = 0u; i < PDM_MESSAGE_OUTPUTS; ++i)
    {
        const Config_Output *const output = &pdmConfig.outputs[i];
        deciAmps[i] = PdmMessages_DeciAmps(counts[sense[i]], output->adc_zero, output->amps_per_count);
    }
    PdmMessages_Currents(deciAmps, data);
    CanTx_Send(&slot, PDM_CAN_CURRENTS_ID, data);
}
#endif

#if PDM_CAN_SEND_ALWAYS_ON
static void SendAlwaysOn(void)
{
    static CanTx_Slot slot;
    /* Na ordem da mensagem. Canais do esquematico: SW6 = PA10, PA9, PB13 e PA8; SW5, canal 3 = PC11 e canal 1 = PC9.
       Sensores: sem leitura, porque a configuracao ainda nao tem calibracao. */
    static const struct { const float *counts; Config_OutputId output; } source[] = {
        { &adcData.smartswitch6[3], OUT_ON_A8 },  { &adcData.smartswitch6[1], OUT_ON_A9 },
        { &adcData.smartswitch6[0], OUT_ON_A10 }, { &adcData.smartswitch6[2], OUT_ON_B13 },
        { &adcData.smartswitch5[3], OUT_ON_C11 }, { NULL, OUT_COUNT },
        { &adcData.smartswitch5[1], OUT_ON_C9 },
    };
    uint16_t deciAmps[PDM_MESSAGE_ALWAYS_ON] = {0};
    uint8_t data[8];

    for (uint32_t i = 0u; i < sizeof(source) / sizeof(source[0]); ++i)
    {
        if (source[i].counts == NULL)
            continue;
        const Config_Output *const output = &pdmConfig.outputs[source[i].output];
        deciAmps[i] = PdmMessages_DeciAmps(*source[i].counts, output->adc_zero, output->amps_per_count);
    }
    PdmMessages_AlwaysOn(deciAmps, data);
    CanTx_Send(&slot, PDM_CAN_ALWAYS_ON_ID, data);
}
#endif

static void SendBoard(void)
{
    static CanTx_Slot slot;
    uint8_t data[8];

    PdmMessages_Board(adcData.temperature, adcData.vref, HAL_GetTick(), data);
    CanTx_Send(&slot, PDM_CAN_BOARD_ID, data);
}

void Heartbeat_Lap(void)
{
    static uint8_t lap;
    const uint8_t stopped = Heartbeat_Check();

    SendStatus(stopped);
#if PDM_CAN_SEND_CURRENTS
    SendCurrents();
#endif
    if (++lap >= PDM_CAN_SLOW_LAPS)
    {
        lap = 0u;
        SendBoard();
    }
#if PDM_CAN_SEND_ALWAYS_ON
    if (lap == PDM_CAN_SLOW_LAPS / 2u)     /* longe da 105: o chip so guarda 3 mensagens por vez */
        SendAlwaysOn();
#endif
    /* Uma tarefa presa em um laco nao deixaria a UART, de prioridade baixa, contar isso ao PC. */
    UartLink_SetUrgent(stopped != 0u);
}

static void Task(void *argument)
{
    (void)argument;
    for (;;)
    {
        osDelay(PDM_CAN_PERIOD_MS);
        Heartbeat_Lap();
    }
}

void Heartbeat_Start(void)
{
    static StaticTask_t control;
    static uint32_t stack[256];
    static const osThreadAttr_t attributes = {
        .name = "heartbeat",
        .cb_mem = &control,
        .cb_size = sizeof(control),
        .stack_mem = stack,
        .stack_size = sizeof(stack),
        .priority = (osPriority_t) osPriorityRealtime,
    };
    if (osThreadNew(Task, NULL, &attributes) == NULL)
        Error_Handler();
}
