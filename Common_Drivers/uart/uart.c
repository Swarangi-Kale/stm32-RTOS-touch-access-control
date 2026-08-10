/*
 * uart.c
 *
 *  Created on: 25-May-2026
 *      Author: Swarangi
 */

#include <ringbuffer/ringbuffer.h>
#include "stm32g0xx.h"
#include <stdint.h>
#include <uart/uart.h>

RingBuffer rb;
uint8_t ring[4];

void uart_init(int clock_speed, int baud_rate){
	  *(volatile uint32_t*)(0x40021034) |= 0x00000001; //give clock to GPIO A for PA2 and PA3


	  *(volatile uint32_t*)(0x50000000) &= ~(0x000000F0); // set moder as alternate function for PA2 and PA3
	  *(volatile uint32_t*)(0x50000000) |= 0x000000A0;

	  *(volatile uint32_t*)(0x50000020) &= ~(0x0000FF00);//set AFRL to AF1 fro PA2 and PA3
	  *(volatile uint32_t*)(0x50000020) |= 0x00001100;

	  *(volatile uint32_t*)(0x4002103C) |= 0x00020000; // give clock to USART2 peripheral
	  *(volatile uint32_t*)(0x40004400) &= ~(0x00000001) ; //disable UART

	  int scaler = clock_speed/baud_rate;

	  *(volatile uint32_t*)(0x4000440C) = scaler; //set baud rate. clock f is 16MHz. reqd baud rate = 115200. thus divisor value reqd = 138.88 = 139 approx
	  *(volatile uint32_t*)(0x40004400) |= 0x0000000D; // In CR1 reg: enable transmission. enable UART. enable receiver.
  }

void uart_interrupt_init(){
	*(volatile uint32_t*)(0x40004400) |= 0x00000020;
	NVIC_EnableIRQ(USART2_IRQn);
}

void USART2_IRQHandler(void){
	if(((*(volatile uint32_t*)(0x4000441C)) & (0x00000020))){
		uint8_t data = *(volatile uint8_t*)(0x40004424);
		rb_push(&rb, data);
	}
}


void uart_transmit(uint8_t data){
	  while(!((*(volatile uint32_t*)(0x4000441C))&(0x00000080))); // only start transmitting when TXE bit of USART_ISR reg is set

	  *(volatile uint8_t*)(0x40004428) = data; //teh register is 32 bits wide but we are transmitting 8 bit data

	  while(!((*(volatile uint32_t*)(0x4000441C))&(0x00000040))); // wait for TC bit

}

char uart_receive(){
	  while(!((*(volatile uint32_t*)(0x4000441C))&(0x00000020)));

	  return (*(volatile uint32_t*)(0x40004424));
}

bool uart_is_data_available(){
	return !rb_is_empty(&rb);
}
