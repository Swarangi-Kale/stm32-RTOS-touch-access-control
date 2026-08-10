

/*
 * mpr121.c
 *
 *  Created on: 19-Jun-2026
 *      Author: Swarangi
 */

#include <mpr121/mpr121.h>

void mpr121_init(){
	int status;

//	  HAL_GPIO_WritePin(GPIOA,GPIO_PIN_5,GPIO_PIN_SET);

	  status = i2c_write(0x5E,0x00); // stop electrodes
	  if(status==-1)
	      error_blink();

//	  HAL_GPIO_WritePin(GPIOA,GPIO_PIN_5,GPIO_PIN_RESET);

	  /* Filter configuration */

	  status=i2c_write(0x2B,0x01);
	  if(status==-1)
	      error_blink();
	  status=i2c_write(0x2C,0x01);
	  if(status==-1)
	      error_blink();
	  status=i2c_write(0x2D,0x00);
	  if(status==-1) while(1);

	  status=i2c_write(0x2E,0x00);
	  if(status==-1) while(1);

	  status=i2c_write(0x2F,0x01);
	  if(status==-1)
	      error_blink();

	  status=i2c_write(0x30,0x01);
	  if(status==-1)
	      error_blink();

	  status=i2c_write(0x31,0xFF);
	  if(status==-1)
	      error_blink();

	  status=i2c_write(0x32,0x02);
	  if(status==-1)
	      error_blink();

	  status=i2c_write(0x33,0x00);
	  if(status==-1) while(1);

	  status=i2c_write(0x34,0x00);
	  if(status==-1) while(1);

	  status=i2c_write(0x35,0x00);
	  if(status==-1) while(1);

	  status=i2c_write(0x36,0x00);
	  if(status==-1) while(1);

	  status=i2c_write(0x37,0x00);
	  if(status==-1) while(1);

	  status=i2c_write(0x38,0x00);
	  if(status==-1) while(1);

	  status=i2c_write(0x39,0x00);
	  if(status==-1) while(1);

	  status=i2c_write(0x3A,0x00);
	  if(status==-1) while(1);

	  status=i2c_write(0x3B,0x00);
	  if(status==-1) while(1);

	  status=i2c_write(0x3C,0x00);
	  if(status==-1) while(1);

	  status=i2c_write(0x3D,0x00);
	  if(status==-1) while(1);

	  status=i2c_write(0x3E,0x00);
	  if(status==-1) while(1);

	  status=i2c_write(0x3F,0x00);
	  if(status==-1) while(1);

	  status=i2c_write(0x40,0x00);
	  if(status==-1) while(1);

	  /* Thresholds for E0 */

	  status=i2c_write(0x41,0x0C);
	  if(status==-1)
	      error_blink();

	  status=i2c_write(0x42,6);
	  if(status==-1)
	      error_blink();

	  /* Thresholds for E11 */

	  status=i2c_write(0x57,0x0C);
	  if(status==-1)
	      error_blink();

	  status=i2c_write(0x58,6);
	  if(status==-1)
	      error_blink();


	  /* Debounce and filter settings */

	  status=i2c_write(0x5B,0x33);
	  if(status==-1)
	      error_blink();

	  status=i2c_write(0x5C,0x10);
	  if(status==-1)
	      error_blink();

	  status=i2c_write(0x5D,0x24);
	  if(status==-1)
	      error_blink();


	  /* Enable electrode 0 and 11 */

//	  status=i2c_transfer(0x5E,0x81);
//	  if(status==-1)
//	      error_blink();

	  status=i2c_write(0x5E,0x8C);
	  if(status==-1)
	      error_blink();
}


void sensor_read_poll(uint8_t* data){ //i can later add something to select whether 0x00 or 0x01 address is to be used depending on which electrode is being used
	uint8_t touch_lsb;
//	uint8_t touch_msb; // since we are considering ele0 pin

	i2c_read(0x00, &touch_lsb);
//	i2c_read(0x01, &touch_msb);
	*data = touch_lsb;

//	uart_transmit((char)*data); // can't directly do this since 0x00 and 0x01 are raw bytes, not printable ASCII. Putty won't visibly show them.

	if(touch_lsb & 0x01){
		uart_transmit('1');
		HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, GPIO_PIN_SET);
//		HAL_GPIO_TogglePin(GPIOA, GPIO_PIN_5);
//		HAL_Delay(200);

	}
	else{
		uart_transmit('0');
		HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, GPIO_PIN_RESET);
	}
	uart_transmit('\r');
	uart_transmit('\n');

//	uart_transmit('\r\n'); cannot bw done since the given function accepts a single character (one byte) input while \r and \n are two bytes. thus \r\n becomes a multicharacter constant

}

