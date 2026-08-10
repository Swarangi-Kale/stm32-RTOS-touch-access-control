/*
 * i2c.h
 *
 *  Created on: 27-May-2026
 *      Author: Swarangi
 */

#ifndef SRC_I2C_H_
#define SRC_I2C_H_

#include <uart/uart.h>

void i2c_init(uint32_t);
int i2c_write(uint8_t, uint8_t);
int i2c_read(uint8_t, uint8_t*);
void write_allRegs();
void error_blink(void);
void sensor_read_poll(uint8_t*);

#endif /* SRC_I2C_H_ */
