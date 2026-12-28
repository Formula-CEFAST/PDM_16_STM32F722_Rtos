#ifndef APP_HEARTBEAT_H_
#define APP_HEARTBEAT_H_

#include <stdint.h>

/* Vigia: diz qual tarefa parou de rodar. So avisa: nao reinicia a PDM nem mexe nas saidas. */

/* Voltas seguidas da vigia, uma a cada 100 ms, sem a tarefa rodar: cerca de 1 s, ou 100 voltas de
   uma tarefa de 10 ms. Sao voltas, e nao tempo, porque gravar a configuracao para o processador por
   ate 0,5 s. A vigia para junto, entao isso conta no maximo uma volta e nao vira alarme falso. */
#define HEARTBEAT_LIMIT      10u

typedef enum { HEARTBEAT_OUTPUTS = 0, HEARTBEAT_SERVOS, HEARTBEAT_ADC, HEARTBEAT_TASKS } Heartbeat_Task;

/* Cada tarefa chama no fim da sua volta. */
void Heartbeat_Alive(Heartbeat_Task task);

/* Uma volta da vigia. Devolve as tarefas paradas agora, um bit para cada. */
uint8_t Heartbeat_Check(void);

uint8_t Heartbeat_Stopped(void);       /* paradas agora */
uint8_t Heartbeat_StoppedEver(void);   /* que ja pararam desde que a PDM ligou */

/* heartbeat_task.c: cria a tarefa, que chama Heartbeat_Lap a cada 100 ms para conferir e enviar. */
void Heartbeat_Start(void);
void Heartbeat_Lap(void);

#endif /* APP_HEARTBEAT_H_ */
