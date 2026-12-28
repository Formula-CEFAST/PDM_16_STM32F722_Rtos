#ifndef APP_TELEMETRY_PACKET_H_
#define APP_TELEMETRY_PACKET_H_

#include <stdint.h>

/* Mude a versao sempre que o formato mudar: o painel recusa versao desconhecida. */
#define TELEMETRY_PACKET_VERSION 2u
#define TELEMETRY_PAYLOAD_SIZE   119u

#define TELEMETRY_PWM_COUNT 5u
#define TELEMETRY_PROTECTED_COUNT 4u
#define TELEMETRY_NO_READING 0x80u     /* somado ao estado: saida ligada e ADC sem responder */

typedef struct
{
    uint8_t  state;                  /* Overcurrent_State */
    uint8_t  retries;
    uint16_t trips;                  /* cortes, ou avisos no modo "so avisa" */
    uint16_t peak;                   /* contagens */
    uint16_t longestMs;              /* maior tempo seguido acima do limite */
} Telemetry_Protection;

/* Correntes, tensoes e temperaturas das SW vao em contagens do ADC (0..4095). */
typedef struct
{
    uint8_t  shortToVbat;            /* bit n = SWn+1 em curto ao +12 V */
    uint32_t uptimeMs;
    uint16_t vddaMv;
    int16_t  mcuTempDeciC;           /* 0,1 grau C */
    uint16_t swCurrent[4][2];        /* SW1..SW4, canais 0 e 1 */
    uint16_t swVoltage[4];
    uint16_t swTemp[4];
    uint16_t sw5[4];
    uint16_t sw6[4];
    uint16_t sensorCurrent;
    uint16_t spareMv[4];             /* analogSpare1..4 */
    uint8_t  pwmPercent[TELEMETRY_PWM_COUNT]; /* PB14, PB15, PC6, PC7, PC8 */
    uint8_t  pins;                   /* bits: PB12, PC12, PA8, PA9, PA10, PB13, PC11 */
    uint8_t  canOut;                 /* bit n = canOutStatus[n] ligado */
    uint8_t  canPwm[8];              /* genericPWMDuty */
    uint16_t adc1Rejected;
    uint16_t adc2Overruns;
    Telemetry_Protection protection[TELEMETRY_PROTECTED_COUNT];   /* PC7, PC6, PB14, PC8 */
} Telemetry_Data;

/* Escreve TELEMETRY_PAYLOAD_SIZE bytes, little-endian, sem espacos entre campos. */
void Telemetry_Encode(const Telemetry_Data *data, uint8_t output[TELEMETRY_PAYLOAD_SIZE]);

#endif /* APP_TELEMETRY_PACKET_H_ */
