#ifndef APP_OVERCURRENT_H_
#define APP_OVERCURRENT_H_

#include <stdbool.h>
#include <stdint.h>

/* Protecao de sobrecorrente de uma saida. Nao usa o HAL e nao mexe no PWM: quem chama passa a
   leitura de cada periodo e desliga a saida quando Overcurrent_IsCut for verdadeiro. */

#define OVERCURRENT_ADC_FULL       4000u    /* contagens: ADC no maximo, conta como acima de qualquer limite */
#define OVERCURRENT_REARM_MS       1000u    /* comando desligado por esse tempo rearma a saida */
#define OVERCURRENT_NEW_START_MS   100u     /* desligada por esse tempo, ligar de novo e outra partida */
#define OVERCURRENT_GOOD_MS        10000u   /* funcionando bem por esse tempo zera as tentativas */
#define OVERCURRENT_NO_READING_MS  100u     /* ligada e sem leitura por esse tempo: aviso */
#define OVERCURRENT_RETRY_FOREVER  255u     /* max_retry: nunca bloqueia */

typedef enum { OVERCURRENT_OFF = 0, OVERCURRENT_WARN, OVERCURRENT_PROTECT } Overcurrent_Mode;

typedef enum
{
    OVERCURRENT_NORMAL = 0,
    OVERCURRENT_COUNTING,    /* acima do limite, ainda dentro do tempo */
    OVERCURRENT_WARNING,     /* passou do tempo no modo WARN: segue ligada */
    OVERCURRENT_CUT,         /* desligada, esperando para tentar de novo */
    OVERCURRENT_BLOCKED      /* acabaram as tentativas: so volta com um rearme */
} Overcurrent_State;

typedef struct
{
    uint16_t zero;           /* contagens sem corrente */
    uint16_t limit;          /* contagens acima de zero; 0 = so o ADC no maximo conta */
    uint16_t start_ms;       /* depois de ligar, corrente alta e tolerada por esse tempo */
    uint16_t trip_ms;        /* depois da partida, tempo acima do limite ate cortar */
    uint16_t retry_delay_ms;
    uint8_t  max_retry;      /* 0 = bloqueia no primeiro corte */
    uint8_t  mode;           /* Overcurrent_Mode */
} Overcurrent_Config;

typedef struct
{
    uint16_t elapsed_ms;     /* desde a chamada anterior */
    bool     commanded;      /* o comando pede a saida ligada, mesmo que ela esteja cortada */
    bool     measured;       /* houve leitura valida neste periodo */
    bool     readable;       /* o duty e longo o bastante para o ADC ler */
    uint16_t value;          /* contagens; so vale com measured */
} Overcurrent_Input;

/* Comece com tudo em zero. Os campos sao para leitura; so este modulo escreve. */
typedef struct
{
    Overcurrent_State state;
    bool     noReading;      /* saida ligada e o ADC sem responder */
    uint8_t  retries;        /* tentativas ja feitas */
    uint16_t trips;          /* cortes, ou avisos no modo WARN, desde o ultimo Reset */
    uint16_t peak;           /* maior leitura, em contagens */
    uint16_t longestMs;      /* maior tempo seguido acima do limite, contando a partida */
    uint32_t onMs;           /* contadores internos */
    uint32_t overMs;
    uint32_t aboveMs;
    uint32_t waitMs;
    uint32_t goodMs;
    uint32_t offMs;
    uint32_t noReadingMs;
} Overcurrent;

/* Esquece tudo, inclusive um bloqueio. Chame ao trocar a configuracao. */
void Overcurrent_Reset(Overcurrent *oc);

/* Libera a saida e zera as tentativas. O historico (trips, peak e longestMs) fica. */
void Overcurrent_Rearm(Overcurrent *oc);

void Overcurrent_ClearHistory(Overcurrent *oc);

/* Chame uma vez por periodo de PWM. */
void Overcurrent_Step(Overcurrent *oc, const Overcurrent_Config *config, const Overcurrent_Input *input);

/* true: a saida tem de ficar em 0. */
bool Overcurrent_IsCut(const Overcurrent *oc);

#endif /* APP_OVERCURRENT_H_ */
