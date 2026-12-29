#ifndef APP_OUTPUT_PROTECTION_H_
#define APP_OUTPUT_PROTECTION_H_

#include "Config/pdm_config.h"
#include "overcurrent.h"

/* Liga a logica de overcurrent.c as saidas PC7, PC6, PB14 e PC8. Nao usa o HAL.
   Tudo roda na tarefa das saidas (OutputTask). */

#define PROTECTED_OUTPUTS    CONFIG_PROTECTED_OUTPUTS  /* OUT_PC7 a OUT_PC8 */
#define PROTECTION_SENSES    4u                        /* SW1 a SW4 */

_Static_assert(OUT_PC8 + 1u == PROTECTED_OUTPUTS, "as saidas protegidas sao as primeiras");
_Static_assert((int)PROTECTION_WARN == (int)OVERCURRENT_WARN &&
               (int)PROTECTION_PROTECT == (int)OVERCURRENT_PROTECT, "modos diferentes");

/* Estado de cada saida, para o depurador e a telemetria. */
extern Overcurrent outputProtection[PROTECTED_OUTPUTS];

/* Le os ajustes da configuracao e esquece o estado anterior. */
void OutputProtection_LoadConfig(const PdmConfig *config);

/* Chame antes das saidas, com o ultimo periodo do ADC2. periods conta os periodos desde a partida. */
void OutputProtection_NewReadings(uint32_t periods, const uint16_t value[PROTECTION_SENSES],
                                  const uint8_t samples[PROTECTION_SENSES], uint32_t now_ms);

/* commanded: o comando pede a saida ligada. readable: o PWM que esta no timer da tempo de ler.
   Devolve true no momento em que uma saida cortada e liberada: a partida tem de recomecar. */
bool OutputProtection_Update(Config_OutputId output, bool commanded, bool readable);

/* Pedidos do PC, atendidos na proxima passagem da tarefa das saidas. mask: bit = Config_OutputId. */
void OutputProtection_RequestRearm(uint8_t mask);
void OutputProtection_RequestClear(uint8_t mask);

bool OutputProtection_IsCut(Config_OutputId output);
bool OutputProtection_AnyCut(void);

/* false: alguma saida esta na partida, contando, em aviso ou esperando para tentar de novo, e a leitura
   de corrente nao pode parar. */
bool OutputProtection_CanPause(void);

#endif /* APP_OUTPUT_PROTECTION_H_ */
