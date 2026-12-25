#ifndef APP_PDM_CONFIG_H_
#define APP_PDM_CONFIG_H_

#include <stdbool.h>
#include <stdint.h>

/* O que pode ser mudado sem mexer na placa. Pinos, timers e leituras ficam no driver_cfg.c. */

#define CONFIG_MAX_INPUTS     32u
#define CONFIG_MAX_CONDITIONS 4u
#define CONFIG_NO_INPUT       0xFFu
#define CONFIG_EXTENDED_ID    0x80000000u     /* marca um ID de 29 bits */

typedef enum { CAN_UNUSED = 0, CAN_BIT, CAN_U8, CAN_S8, CAN_U16, CAN_S16 } Config_CanType;

/* Valor lido da CAN. 16 bits: byte mais alto primeiro, como na Megasquirt. */
typedef struct
{
    uint32_t id;
    uint8_t  type;           /* Config_CanType */
    uint8_t  byte;           /* posicao na mensagem, 0 a 7 */
    uint8_t  bit;            /* so para CAN_BIT */
    float    scale;          /* valor = lido * scale + offset */
    float    offset;
} Config_CanInput;

typedef enum { COMPARE_ABOVE = 0, COMPARE_BELOW, COMPARE_EQUAL, COMPARE_DIFFERENT } Config_Compare;

typedef struct
{
    uint8_t input;           /* indice em inputs[]; CONFIG_NO_INPUT = condicao vazia */
    uint8_t compare;         /* Config_Compare */
    float   on_value;
    float   off_value;       /* ABOVE e BELOW: valor em que volta a ser falsa */
} Config_Condition;

typedef struct
{
    Config_Condition conditions[CONFIG_MAX_CONDITIONS];
    bool     any;            /* true: basta uma (OU). false: todas (E) */
    uint8_t  on_duty;        /* duty com a logica verdadeira */
    uint8_t  duty_input;     /* duty com a logica falsa; CONFIG_NO_INPUT = desligada */
    bool     soft_start;     /* vale para a logica e para o modo de teste */
    /* Guardados, mas ainda sem efeito: a protecao de sobrecorrente nao esta ativa. */
    float    max_current;
    uint16_t retry_delay_ms;
    uint8_t  max_retry;
    uint8_t  max_time_overcurrent;
} Config_Output;

typedef enum { OUT_PC7 = 0, OUT_PC6, OUT_PB14, OUT_PC8, OUT_ALTERNATOR, OUT_COUNT } Config_OutputId;

typedef struct
{
    Config_CanInput inputs[CONFIG_MAX_INPUTS];
    Config_Output   outputs[OUT_COUNT];
    uint8_t servo_input;     /* servos 1 e 2 */
    uint8_t esc_input;       /* PWM 1, 2 e 5 */
} PdmConfig;

extern PdmConfig pdmConfig;

#endif /* APP_PDM_CONFIG_H_ */
