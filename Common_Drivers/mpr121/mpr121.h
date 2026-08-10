/*
 * mpr121.h
 *
 *  Created on: 19-Jun-2026
 *      Author: Swarangi
 */

#ifndef MPR121_MPR121_H_
#define MPR121_MPR121_H_

#include <uart/uart.h>
#include <i2c/i2c.h>

#include "stm32g0xx_hal.h"

void mpr121_init();
void sensor_read_poll(uint8_t*);


#endif /* MPR121_MPR121_H_ */
