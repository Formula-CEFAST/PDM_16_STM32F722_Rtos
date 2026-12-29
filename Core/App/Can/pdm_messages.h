#ifndef APP_PDM_MESSAGES_H_
#define APP_PDM_MESSAGES_H_

#include <stdbool.h>
#include <stdint.h>

/* Mensagens que a PDM envia pela CAN. ID padrao de 11 bits, 8 bytes, 2 bytes = o mais alto primeiro,
   como a Megasquirt le (B2U e B2S). Sem HAL, para testar no PC. */

#define PDM_CAN_STATUS_ID    102u      /* decimal */
#define PDM_CAN_CURRENTS_ID  103u
#define PDM_CAN_BOARD_ID     105u
#define PDM_CAN_ALWAYS_ON_ID 109u
#define PDM_CAN_PERIOD_MS    100u      /* 102 e 103 */
#define PDM_CAN_SLOW_LAPS    10u       /* 105 e 109: uma vez a cada 10 voltas, 1 s */

/* As correntes so saem depois da calibracao: antes dela a PDM nao sabe converter para amperes.
   Calibrou os sensores? Troque 0 por 1. O firmware de teste com loopback sempre envia. */
#ifdef PDM_CAN_LOOPBACK
#define PDM_CAN_SEND_CURRENTS  1
#define PDM_CAN_SEND_ALWAYS_ON 1
#else
#define PDM_CAN_SEND_CURRENTS  0
#define PDM_CAN_SEND_ALWAYS_ON 0
#endif

#define PDM_MESSAGE_OUTPUTS  4u        /* PC7, PC6, PB14, PC8 */
#define PDM_MESSAGE_ALWAYS_ON 7u       /* PA8, PA9, PA10, PB13, PC11, sensores, PC9 */

typedef enum
{
    PDM_NORMAL = 0,
    PDM_WARNING,                       /* sobrecorrente no modo so avisa, ou curto com o +12 V */
    PDM_CUT,
    PDM_BLOCKED,
    PDM_TASK_STOPPED
} Pdm_General;

/* Bits de Pdm_Status.outputsOn */
enum { PDM_ON_PC7 = 0x01, PDM_ON_PC6 = 0x02, PDM_ON_PB14 = 0x04, PDM_ON_PC8 = 0x08,
       PDM_ON_PB12 = 0x10, PDM_ON_PB15 = 0x20, PDM_ON_PC12 = 0x40 };

typedef struct
{
    uint8_t counter;                   /* soma 1 a cada envio */
    uint8_t outputsOn;                 /* o que esta no pino, e nao o que foi pedido */
    uint8_t overcurrent[PDM_MESSAGE_OUTPUTS]; /* Overcurrent_State */
    uint8_t stoppedTasks;              /* bit = Heartbeat_Task */
    uint8_t shortToVbat;               /* bit n = SWn+1 */
    uint8_t major, minor;              /* versao do firmware */
} Pdm_Status;

void PdmMessages_Status(const Pdm_Status *status, uint8_t data[8]);

/* Corrente em 0,1 A. Sem calibracao (amps_per_count = 0) da 0. */
uint16_t PdmMessages_DeciAmps(float counts, uint16_t zero, float amps_per_count);

/* PC7, PC6, PB14, PC8. */
void PdmMessages_Currents(const uint16_t deciAmps[PDM_MESSAGE_OUTPUTS], uint8_t data[8]);

/* Placa: temperatura do chip em 0,1 C (com sinal), 3,3 V em mV e tempo ligada em segundos. */
void PdmMessages_Board(float celsius, float volts, uint32_t uptimeMs, uint8_t data[8]);

/* PA8, PA9, PA10, PB13, PC11, sensores e PC9, um byte cada, em 0,1 A. Acima de 25,5 A fica em 255. */
void PdmMessages_AlwaysOn(const uint16_t deciAmps[PDM_MESSAGE_ALWAYS_ON], uint8_t data[8]);

#endif /* APP_PDM_MESSAGES_H_ */
