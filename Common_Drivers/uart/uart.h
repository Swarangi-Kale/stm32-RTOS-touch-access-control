/*
 * uart.h
 *
 *  Created on: 25-May-2026
 *      Author: Swarangi
 */

#ifndef SRC_UART_H_
#define SRC_UART_H_

#include "ringbuffer.h"

extern RingBuffer rb;
extern uint8_t ring[4];

void uart_init(int, int);
void uart_interrupt_init();
void USART2_IRQHandler(void);
void uart_transmit(char);
char uart_receive();
bool uart_is_data_available();

#endif /* SRC_UART_H_ */
