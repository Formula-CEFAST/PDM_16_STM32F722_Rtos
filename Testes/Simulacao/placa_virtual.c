/*
 * Placa virtual: o firmware de teste rodando no PC, para testar os scripts antes da placa.
 *
 * E o codigo de verdade: comandos da serial, saidas, protecao, vigia, mensagens e recepcao da CAN.
 * Aqui ficam o relogio, a leitura do ADC2 e a CAN em loopback. Carregada por placa_virtual.py.
 */

#include "Adc/adc_manager.h"
#include "BootProtocol/boot_receiver.h"
#include "Can/can_manager.h"
#include "Config/config_store.h"
#include "Saidas/output_control.h"
#include "Saidas/servo.h"
#include "Saidas/output_protection.h"
#include "Uart/boot_service.h"
#include "Uart/can_list.h"
#include "Uart/can_test.h"
#include "Uart/config_link.h"
#include "Uart/current_sim.h"
#include "Uart/heartbeat_link.h"
#include "Uart/output_test.h"
#include "Uart/protection_link.h"
#include "Uart/telemetry.h"
#include "Uart/uart_link.h"
#include "Uart/version_link.h"
#include "Vigia/heartbeat.h"
#include <stdlib.h>
#include <string.h>

TIM_TypeDef fakeTim2, fakeTim3, fakeTim4, fakeTim8, fakeTim12;
ADC_TypeDef fakeAdc1, fakeAdc2;
GPIO_TypeDef fakePorts[3];
uint32_t fakeTick;
TIM_HandleTypeDef htim2 = { &fakeTim2 }, htim3 = { &fakeTim3 }, htim4 = { &fakeTim4 }, htim12 = { &fakeTim12 };

void Error_Handler(void) { abort(); }
void osDelay(uint32_t ms) { (void)ms; }
osThreadId_t osThreadNew(void (*task)(void *), void *argument, const osThreadAttr_t *attributes)
{
    (void)task; (void)argument;
    return (osThreadId_t)attributes;
}

/* ================= Configuracao: so na memoria ================= */

bool ConfigStore_Load(PdmConfig *config) { (void)config; return false; }
bool ConfigStore_Save(const PdmConfig *config) { (void)config; return true; }
bool BootService_AnyOutputActive(void)
{
    return (Outputs_GetPins() != 0u) || OutputProtection_AnyCut();
}

/* ================= ADC2: 600 contagens com a saida ligada ================= */

static const TIM_TypeDef *const senseTimer[4] = { &fakeTim3, &fakeTim3, &fakeTim3, &fakeTim12 };

uint32_t ADC_GetSwPeriod(uint16_t value[4], uint8_t samples[4])
{
    const uint32_t compare[4] = { senseTimer[0]->CCR3, senseTimer[1]->CCR1, senseTimer[2]->CCR2, senseTimer[3]->CCR1 };
    for (uint32_t i = 0u; i < 4u; ++i)
    {
        samples[i] = (compare[i] > 1000u) ? 10u : 0u;
        value[i] = (samples[i] > 0u) ? 600u : 0u;
    }
    return fakeTick / 10u;
}

void ADC_AllowSelector(bool allowed) { (void)allowed; }

void ADC_GetDiagnostics(uint8_t *shortToVbat, uint16_t *adc1Rejected, uint16_t *adc2Overruns)
{
    *shortToVbat = 0u;
    *adc1Rejected = *adc2Overruns = 0u;
}

/* ================= CAN em loopback ================= */

static CAN_TypeDef canRegisters = { .MCR = (1u << 6) | (1u << 4), .BTR = 3u << 30 };  /* ABOM, NART, SILM, LBKM */
CAN_HandleTypeDef hcan1 = { &canRegisters };
static CAN_RxHeaderTypeDef looped;
static uint8_t loopedData[8];
void HAL_CAN_RxFifo0MsgPendingCallback(CAN_HandleTypeDef *hcan);

HAL_StatusTypeDef HAL_CAN_ConfigFilter(CAN_HandleTypeDef *hcan, const CAN_FilterTypeDef *filter)
{ (void)hcan; (void)filter; return HAL_OK; }
void CAN_UseTestRx(void) { }
HAL_StatusTypeDef HAL_CAN_Start(CAN_HandleTypeDef *hcan) { (void)hcan; return HAL_OK; }
HAL_StatusTypeDef HAL_CAN_Init(CAN_HandleTypeDef *hcan) { (void)hcan; return HAL_OK; }
HAL_StatusTypeDef HAL_CAN_ActivateNotification(CAN_HandleTypeDef *hcan, uint32_t interrupts)
{ (void)hcan; (void)interrupts; return HAL_OK; }
uint32_t HAL_CAN_IsTxMessagePending(const CAN_HandleTypeDef *hcan, uint32_t mailboxes)
{ (void)hcan; (void)mailboxes; return 0u; }
HAL_StatusTypeDef HAL_CAN_AbortTxRequest(CAN_HandleTypeDef *hcan, uint32_t mailboxes)
{ (void)hcan; (void)mailboxes; return HAL_OK; }

HAL_StatusTypeDef HAL_CAN_GetRxMessage(CAN_HandleTypeDef *hcan, uint32_t fifo, CAN_RxHeaderTypeDef *header,
                                       uint8_t data[])
{
    (void)hcan; (void)fifo;
    *header = looped;
    memcpy(data, loopedData, 8u);
    return HAL_OK;
}

HAL_StatusTypeDef HAL_CAN_AddTxMessage(CAN_HandleTypeDef *hcan, const CAN_TxHeaderTypeDef *header,
                                       const uint8_t data[], uint32_t *mailbox)
{
    looped = (CAN_RxHeaderTypeDef){ .StdId = header->StdId, .IDE = header->IDE, .RTR = header->RTR, .DLC = header->DLC };
    memcpy(loopedData, data, 8u);
    *mailbox = CAN_TX_MAILBOX0;
    canRegisters.TSR |= CAN_TSR_TXOK0;
    HAL_CAN_RxFifo0MsgPendingCallback(hcan);
    return HAL_OK;
}

/* ================= Serial ================= */

static uint8_t output[4096];
static uint32_t outputCount;
static Boot_Receiver receiver;

bool UartLink_IsBusy(void) { return false; }
void UartLink_SetUrgent(bool urgent) { (void)urgent; }
bool UartLink_Send(uint8_t command, uint16_t sequence, const uint8_t *payload, uint16_t length)
{
    outputCount += (uint32_t)BootProtocol_BuildFrame(command, sequence, payload, length, &output[outputCount],
                                                     sizeof(output) - outputCount);
    return true;
}

static void Dispatch(const Boot_FrameView *request)
{
    switch (request->command)
    {
        case TELEMETRY_COMMAND:    Telemetry_OnRequest(); break;
        case OUTPUT_TEST_COMMAND:  OutputTest_OnRequest(request); break;
        case CAN_LIST_COMMAND:     CanList_OnRequest(request); break;
        case CONFIG_READ_COMMAND:  ConfigLink_OnRead(request); break;
        case CONFIG_WRITE_COMMAND: ConfigLink_OnWrite(request); break;
        case CONFIG_SAVE_COMMAND:  ConfigLink_OnSave(request); break;
        case PROTECTION_COMMAND:   ProtectionLink_OnRequest(request); break;
        case CURRENT_SIM_COMMAND:  CurrentSim_OnRequest(request); break;
        case VERSION_COMMAND:      VersionLink_OnRequest(request); break;
        case HEARTBEAT_COMMAND:    HeartbeatLink_OnRequest(request); break;
        case CAN_TEST_COMMAND:     CanTest_OnRequest(request); break;
        default: break;
    }
}

void Placa_Start(void)
{
    BootReceiver_Init(&receiver);
    fakeTim3.ARR = fakeTim12.ARR = 9999u;          /* como no tim.c: a telemetria divide por ele */
    Outputs_LoadConfig();
    Servo_InitConfig();
    OutputManager_Init();
    adcData.temperature = -12.5f;                  /* negativa, para testar o sinal */
    adcData.vref = 3.297f;
    for (uint32_t i = 0u; i < 4u; ++i)             /* um valor diferente em cada canal */
    {
        adcData.smartswitch5[i] = 300.0f + 100.0f * (float)i;
        adcData.smartswitch6[i] = 1000.0f + 400.0f * (float)i;
    }
    CAN_Manager_Init();
}

void Placa_Write(const uint8_t *bytes, uint32_t count)
{
    Boot_FrameView request;
    for (uint32_t i = 0u; i < count; ++i)
        if (BootReceiver_PushByteTimed(&receiver, bytes[i], fakeTick, &request) == BOOT_RX_FRAME_READY)
            Dispatch(&request);
}

uint32_t Placa_Read(uint8_t *bytes)
{
    const uint32_t count = outputCount;
    memcpy(bytes, output, count);
    outputCount = 0u;
    return count;
}

/* Um milissegundo. Uma tarefa presa em um laco para tambem as de prioridade menor. */
void Placa_Step(void)
{
    const bool servosHeld = CanTest_IsHeld(HEARTBEAT_SERVOS), adcHeld = CanTest_IsHeld(HEARTBEAT_ADC);

    ++fakeTick;
    if (fakeTick % 10u == 0u)
    {
        if (!servosHeld)
        {
            Servos_Update();
            Heartbeat_Alive(HEARTBEAT_SERVOS);
        }
        if (!adcHeld)
            Heartbeat_Alive(HEARTBEAT_ADC);
        if (!servosHeld && !adcHeld && !CanTest_IsHeld(HEARTBEAT_OUTPUTS))
        {
            OutputTask(NULL);
            HAL_GPIO_WritePin(Alternator_Relay_GPIO_Port, Alternator_Relay_Pin, genericPWMDuty[7]);
            Heartbeat_Alive(HEARTBEAT_OUTPUTS);
        }
    }
    if (fakeTick % 100u == 0u)
        Heartbeat_Lap();
    (void)Telemetry_Service();
}
