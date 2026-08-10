/*
 * blinkLED.c
 *
 *  Created on: 26-May-2026
 *      Author: Swarangi
 */
#include <blinkLED/blinkLED.h>
#include "stm32g0xx.h"
#include <stdio.h>
#include <stdint.h>

void gpio_portA_init(){
	  *(volatile uint32_t*)(0x40021034) |= 0x00000001; // RCC clock enable to port a

	  *(volatile uint32_t*)(0x50000000) &= ~(3<<10); // setting bits 11:10 both to 0
	  *(volatile uint32_t*)(0x50000000) |= (1<<10); // setting bit 10 to 1 so we have (11:10 = 01)
	  *(volatile uint32_t*)(0x50000000) &= ~(3<<18); //clear the bits of moder10 to set pin PA10 as input
//	  int test = 0;
}

void tim3_polling_init(){
	*(volatile uint32_t*)(0x4002103C) |= 0x00000002; //give clock

	*(volatile uint32_t*)(0x40000400) &= ~(1 << 0); // disable counter since we are setting psc and arr values and can start the counter after that

	*(volatile uint32_t*)(0x40000428) = 0x003F; //set prescalar value
	*(volatile uint32_t*)(0x4000042C) = 0x0FFFF; // set arr value

    *(volatile uint32_t*)(0x40000414) |= 1; //force update to apply prescalar value

	*(volatile uint32_t*)(0x40000400) |= 0x0001; // enable counter
}

void tim3_interrupt_init(){
	*(volatile uint32_t*)(0x4002103C) |= 0x00000002; //give clock (system freq is 64MHz)

	*(volatile uint32_t*)(0x40000400) &= ~(1 << 0); // disable counter since we are setting psc and arr values and can start the counter after that

	*(volatile uint32_t*)(0x40000428) = 0xF9FF; //set prescalar value (we want timer clock to be 1kHz. Thus prescaler of 64000-1 = 63999.)
	*(volatile uint32_t*)(0x4000042C) = 0x0BB8; // set arr value (for 1kHz clock, 3000 counts will give 3 seconds delay)

	*(volatile uint32_t*)(0x4000040C) = 0x00000001; //enable update interrupt

	*(volatile uint32_t*)(0x40000410) &=~(1<<0); //clearing update interrupt flag

	NVIC_EnableIRQ(TIM3_IRQn);

    *(volatile uint32_t*)(0x40000414) |= 1; //force update to apply prescalar value
//    *(volatile uint32_t*)(0x50000014) |= (1<<5); // set PA5
	*(volatile uint32_t*)(0x40000400) |= 0x0001; // enable counter

}


//void TIM3_IRQHandler(void){
//	*(volatile uint32_t*)(0x40000410) &=~(1<<0);
//	*(volatile uint32_t*)(0x50000014) ^= (1<<5);
//
//}

void delay_fn(){
	*(volatile uint32_t*)(0x40000424) = 0x0;

	while((*(volatile uint32_t*)(0x40000424)) < 1000000);
}

void delay_us(uint16_t us)
{
	*(volatile uint32_t*)(0x40000424) = 0;
    while((*(volatile uint32_t*)(0x40000424)) < us);
}

void delay_ms(uint16_t ms)
{
    while(ms--)
    {
        delay_us(1000);  // 1000 ticks = 1000us = 1ms at 1MHz TIM3
    }
}
