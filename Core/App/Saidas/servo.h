/*
 * servo.h
 *
 *  Created on: 5 de fev. de 2026
 *      Author: diogo
 */

#ifndef APP_SERVO_H_
#define APP_SERVO_H_

/* Servos e ESC. Os pulsos, os periodos e quem comanda cada um ficam em pdmConfig. */

void Servo_InitConfig(void);

/* Passa o comando atual para os timers. Chame periodicamente. */
void Servos_Update(void);

#endif /* APP_SERVO_H_ */
