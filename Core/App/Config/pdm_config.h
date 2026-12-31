#ifndef APP_PDM_CONFIG_H_
#define APP_PDM_CONFIG_H_

#include <stdbool.h>
#include <stdint.h>

/* O que pode ser mudado sem mexer na placa. Pinos, timers e leituras ficam no driver_cfg.c.
   PdmConfig vai igual para a Flash e para o Pitwall: mudou um campo, mude CONFIG_VERSION e o
   electron/pdm/config.ts do Pitwall. */

#define CONFIG_VERSION        5u
#define CONFIG_NAME_SIZE      24u             /* UTF-8, completado com zeros */
#define CONFIG_MAX_INPUTS     32u
#define CONFIG_MAX_CONDITIONS 4u
#define CONFIG_NO_INPUT       0xFFu
#define CONFIG_EXTENDED_ID    0x80000000u     /* marca um ID de 29 bits */

typedef enum { CAN_UNUSED = 0, CAN_BIT, CAN_U8, CAN_S8, CAN_U16, CAN_S16 } Config_CanType;

/* Valor lido da CAN. 16 bits: byte mais alto primeiro, como na Megasquirt. */
typedef struct
{
    uint32_t id;
    float    scale;          /* valor = lido * scale + offset */
    float    offset;
    uint8_t  type;           /* Config_CanType */
    uint8_t  byte;           /* posicao na mensagem, 0 a 7 */
    uint8_t  bit;            /* so para CAN_BIT */
    uint8_t  reserved;
    char     name[CONFIG_NAME_SIZE];
} Config_CanInput;

typedef enum { COMPARE_ABOVE = 0, COMPARE_BELOW, COMPARE_EQUAL, COMPARE_DIFFERENT } Config_Compare;

typedef struct
{
    float   on_value;
    float   off_value;       /* ABOVE e BELOW: valor em que volta a ser falsa */
    uint8_t input;           /* indice em inputs[]; CONFIG_NO_INPUT = condicao vazia */
    uint8_t compare;         /* Config_Compare */
    uint8_t reserved[2];
} Config_Condition;

/* So as saidas com leitura de corrente: OUT_PC7 a OUT_PC8. PROTECT exige calibracao e max_current. */
typedef enum { PROTECTION_OFF = 0, PROTECTION_WARN, PROTECTION_PROTECT } Config_Protection;
#define CONFIG_PROTECTED_OUTPUTS 4u

typedef struct
{
    Config_Condition conditions[CONFIG_MAX_CONDITIONS];
    float    max_current;    /* A. Este e os 5 seguintes, max_retry e protection sao da sobrecorrente */
    float    amps_per_count; /* corrente de cada contagem do ADC; 0 = ainda sem calibracao */
    uint16_t adc_zero;       /* contagens lidas sem corrente */
    uint16_t retry_delay_ms;
    uint16_t start_ms;       /* depois de ligar, corrente alta e tolerada por esse tempo */
    uint16_t trip_ms;        /* depois da partida, tempo acima do limite ate cortar */
    uint8_t  any;            /* 1: basta uma condicao (OU). 0: todas (E) */
    uint8_t  on_duty;        /* duty com a logica verdadeira */
    uint8_t  duty_input;     /* duty com a logica falsa; CONFIG_NO_INPUT = desligada */
    uint8_t  soft_start;     /* vale para a logica e para o modo de teste */
    uint8_t  max_retry;      /* 255 = tenta para sempre */
    uint8_t  protection;     /* Config_Protection */
    uint8_t  reserved[2];
    char     name[CONFIG_NAME_SIZE];
} Config_Output;

/* As AlwaysOn ficam por ultimo. Elas e o rele so ligam e desligam, e o duty e o soft start nao
   valem. Uma AlwaysOn sem nenhuma condicao fica sempre ligada. */
typedef enum
{
    OUT_PC7 = 0, OUT_PC6, OUT_PB14, OUT_PC8, OUT_ALTERNATOR,
    OUT_ON_B13, OUT_ON_A8, OUT_ON_A9, OUT_ON_A10, OUT_ON_C11, OUT_ON_C9,
    OUT_COUNT,
    OUT_FIRST_ALWAYS_ON = OUT_ON_B13
} Config_OutputId;

/* Sinais de pulso. pulse_0_us maior que pulse_100_us inverte o sentido. */
typedef enum { SERVO_1 = 0, SERVO_2, SERVO_PWM1, SERVO_PWM2, SERVO_PWM5, SERVO_COUNT } Config_ServoId;

#define CONFIG_PULSE_MIN_US 500u
#define CONFIG_PULSE_MAX_US 2500u

typedef struct
{
    uint16_t pulse_0_us;     /* pulso com o comando em 0%; e tambem o de antes da primeira mensagem */
    uint16_t pulse_100_us;
} Config_Servo;

typedef struct
{
    Config_CanInput inputs[CONFIG_MAX_INPUTS];
    Config_Output   outputs[OUT_COUNT];
    uint8_t servo_input;     /* servos 1 e 2 */
    uint8_t esc_input;       /* PWM 1, 2 e 5 */
    uint8_t servo_period_ms; /* servos 1 e 2: 20, 10 ou 5 (50, 100 ou 200 Hz) */
    uint8_t esc_period_ms;   /* PWM 1, 2 e 5 */
    Config_Servo servos[SERVO_COUNT];
} PdmConfig;

_Static_assert(sizeof(Config_CanInput) == 40u && sizeof(Config_Condition) == 12u &&
               sizeof(Config_Output) == 96u && sizeof(PdmConfig) == 2360u, "formato gravado mudou");

extern PdmConfig pdmConfig;          /* em uso; comeca com o padrao */

/* A versao 4 e igual, sem os pulsos e os periodos dos servos. A 3 tambem nao tinha a ultima saida (PC9). */
#define CONFIG_V4_SIZE 2340u
#define CONFIG_V3_SIZE (CONFIG_V4_SIZE - sizeof(Config_Output))

/* Convertem uma configuracao antiga. O que faltava entra como era: servos a 50 Hz com os pulsos de
   fabrica, e a PC9 sempre ligada. */
void PdmConfig_FromV4(const uint8_t old[CONFIG_V4_SIZE], PdmConfig *config);
void PdmConfig_FromV3(const uint8_t old[CONFIG_V3_SIZE], PdmConfig *config);

#define CONFIG_CHECK_OK     0u
#define CONFIG_CHECK_INPUT  1u       /* + indice da entrada */
#define CONFIG_CHECK_OUTPUT 33u      /* + indice da saida */
#define CONFIG_CHECK_SERVO  (CONFIG_CHECK_OUTPUT + OUT_COUNT)

/* CONFIG_CHECK_OK, ou o codigo do primeiro item errado. */
uint8_t PdmConfig_Check(const PdmConfig *config);

#endif /* APP_PDM_CONFIG_H_ */
