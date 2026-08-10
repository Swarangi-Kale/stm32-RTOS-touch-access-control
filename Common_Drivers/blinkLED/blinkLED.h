/*
 * blinkLED.h
 *
 *  Created on: 26-May-2026
 *      Author: Swarangi
 */

#include <stdint.h>

#ifndef SRC_BLINKLED_H_
#define SRC_BLINKLED_H_

void gpio_portA_init();
void tim3_polling_init();
void tim3_interrupt_init();

//void TIM3_IRQHandler(void);
void delay_fn();
void delay_us(uint16_t);
void delay_ms(uint16_t);

#endif /* SRC_BLINKLED_H_ */
