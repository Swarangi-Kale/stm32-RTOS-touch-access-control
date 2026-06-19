/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "cmsis_os.h"
#include <string.h>
#include <stdio.h>

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"


#include "blinkLED.h"
#include "ringbuffer.h"
#include "uart.h"
#include "i2c.h"

I2C_HandleTypeDef hi2c1;

/* Definitions for defaultTask */
osThreadId_t defaultTaskHandle;
const osThreadAttr_t defaultTask_attributes = {
  .name = "defaultTask",
  .priority = (osPriority_t) osPriorityNormal,
  .stack_size = 128 * 4
};

void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_I2C1_Init(void);
void StartDefaultTask(void *argument);

void SensorTask(void *pvParameters);
void ProcessTask(void *argument);
void LogTask(void *pvParameters);
void LEDTask(void *pvParameters);
void TimerTask(void* pvParameters); ////   OR NAME IT "HeartbeatTask"
void MonitorTask(void* pvParameters);

QueueHandle_t sensorQueue;
QueueHandle_t logQueue;

SemaphoreHandle_t uartMutex;

TaskHandle_t ledTaskHandle;
TaskHandle_t timerTaskHandle;
TaskHandle_t monitorTaskHandle;
TaskHandle_t logTaskHandle;
TaskHandle_t processTaskHandle;
TaskHandle_t sensorTaskHandle;

typedef struct{ //should i also add the timestamp?
	char uartMsg[100];
}LogMsg;

typedef struct{
	uint8_t sensor_msb;
	uint8_t sensor_lsb;
	int status_0;
	int status_11;
	uint32_t timestamp;
//	TickType_t timestamp;
}SensorMsg;

typedef enum{
	Wait_For_E0,
	Wait_For_E11,
	ACCESS_GRANTED
}TouchState;


volatile uint32_t i2cErrorCount = 0;
volatile uint32_t SensorQueueOverwriteCount = 0;
volatile uint32_t logQueueOverwriteCount = 0;
volatile uint32_t sensorCount = 0;
volatile uint32_t processCount = 0;
volatile uint32_t logCount = 0;
volatile uint32_t ledOnCount = 0;
volatile uint32_t notifySentCount = 0;


//to resolve LEDTask not getting created/working issue
BaseType_t result;
size_t freeHeap;
volatile UBaseType_t watermark_sens, watermark_process, watermark_log, watermark_led, watermark_timer;

volatile BaseType_t notifyState;
volatile BaseType_t getNotifState;

int check_here = 0;
volatile uint32_t debug;

uint32_t time_1, time_2;









int main(void)
{

////////////////
	//initializATIONS
////////////////

  HAL_Init();

  SystemClock_Config();
  gpio_portA_init();

  uart_init(64000000, 115200);
  i2c_init(0x10B17DB5);
  write_allRegs();

  sensorQueue = xQueueCreate(6, sizeof(SensorMsg));
  if(sensorQueue == NULL){
	  Error_Handler();
  }
  logQueue = xQueueCreate(8, sizeof(LogMsg));
  if(logQueue == NULL){
	  Error_Handler();
  }

  uartMutex = xSemaphoreCreateMutex();
  if(uartMutex == NULL){
  	  Error_Handler();
  }

  if(xTaskCreate(SensorTask, "Sensor", 64, NULL, 3, &sensorTaskHandle) != pdPASS){
	  Error_Handler();
  }

  if(xTaskCreate(ProcessTask,"Process",128,NULL, 3, &processTaskHandle) != pdPASS){
	  Error_Handler();
  }

  if(xTaskCreate(LogTask, "Display", 128, NULL, 1, &logTaskHandle) != pdPASS){
	  Error_Handler();
  }

  result = xTaskCreate(LEDTask, "LEDBlink", 128, NULL, 1, &ledTaskHandle);
  if(result != pdPASS){
	  i2cErrorCount = 999;   // easy debug marker
	  Error_Handler();
  }

  if(xTaskCreate(TimerTask, "Interrupt", 128, NULL, 2, &timerTaskHandle) != pdPASS){
	  Error_Handler();
  }

  if(xTaskCreate(MonitorTask, "Monitor", 128, NULL, 1, &monitorTaskHandle) != pdPASS){
	  Error_Handler();
  }

//  debug = (uint32_t)timerTaskHandle;

//  tim3_interrupt_init();
//  check_here = 1;
  vTaskStartScheduler();

  while (1)
  {

  }
}

void SensorTask(void* pvParameters){
	SensorMsg msg;

	uint8_t last_msb = 0, last_lsb = 0; //is it fine if i declare them here?

	TickType_t xLastWakeTime = xTaskGetTickCount();

	while(1){
		msg.status_0 = i2c_read(0x00, &msg.sensor_lsb);
		msg.status_11 = i2c_read(0x01, &msg.sensor_msb);

		msg.timestamp = xTaskGetTickCount(); //is this correct?

		if((msg.status_0 != 0)||(msg.status_11 != 0)){
			i2cErrorCount++;
			if(i2cErrorCount = 5){ //so that the notification gets sent only once and not every time the error count grows beyond 5. later add something to set this back to 0 if the i2c error is fixed
	        	xTaskNotify(ledTaskHandle, 2, eSetValueWithOverwrite);
			}

			vTaskDelayUntil(&xLastWakeTime, pdMS_TO_TICKS(20));
			continue;
		}



		if((last_msb != msg.sensor_msb) || (last_lsb != msg.sensor_lsb)){
			if(xQueueSend(sensorQueue, &msg, 0) != pdPASS){
				SensorQueueOverwriteCount++;
			}

			last_msb = msg.sensor_msb;
			last_lsb = msg.sensor_lsb;
		}
		vTaskDelayUntil(&xLastWakeTime, pdMS_TO_TICKS(20));
	}
}

void ProcessTask(void* argument){
	SensorMsg msg;
	LogMsg log; //is creating this instant here correct or should i create it inside the while loop?

	uint8_t touch_info_0 = 0;
	uint8_t touch_info_11 = 0;

	strcpy(log.uartMsg, "Entered Process Task\r\n");
	xQueueSend(logQueue, &log, 0);
	logCount++;

	TouchState state = Wait_For_E0;
	TickType_t timeout = portMAX_DELAY;

	while(1){

		if(state == Wait_For_E0){
					timeout = portMAX_DELAY;
				} else if (state == Wait_For_E11){
					timeout = pdMS_TO_TICKS(2000);
				} else{
					timeout = pdMS_TO_TICKS(3000);
				}

		if(xQueueReceive(sensorQueue, &msg, timeout) != pdPASS){ //no changes in touches to be made once access is granted and till it is revoked

			if(state == Wait_For_E11){
		        strcpy(log.uartMsg, "Timeout\r\n");
			    xQueueSend(logQueue, &log, 0);
	            state = Wait_For_E0;
	        }

			else if(state == ACCESS_GRANTED){

	        	xTaskNotify(ledTaskHandle, 0, eSetValueWithOverwrite);
	            strcpy(log.uartMsg, "ACCESS REVOKED\r\n");
			    xQueueSend(logQueue, &log, 0);
			    state = Wait_For_E0;
			}
					continue;
		}

		touch_info_0 = (msg.sensor_lsb>>0) & (1U);
		touch_info_11 = (msg.sensor_msb>>3) & (1U);

		switch(state){
		case(Wait_For_E0):
				if((touch_info_0 == 1) && (touch_info_11 != 1)){

//					strcpy(log.uartMsg, "E0 Touched\r\n");
					snprintf(log.uartMsg, sizeof(log.uartMsg), "E0 Touched at: %lu ms\r\n", msg.timestamp);
					xQueueSend(logQueue, &log, 0); //need too check if the buffer is full

					state = Wait_For_E11;
				}

			break;

		case(Wait_For_E11):
				if(touch_info_0 == 0){
					state = Wait_For_E0;

					strcpy(log.uartMsg, "E0 Released\r\n");
					xQueueSend(logQueue, &log, 0);
					break;
				}

				if(touch_info_11 == 1){
					strcpy(log.uartMsg, "ACCESS GRANTED\r\n");
					xQueueSend(logQueue, &log, 0); //need too check if the buffer is full

					xTaskNotify(ledTaskHandle, 1, eSetValueWithOverwrite); //0== switch off led, 1== switch on led, 3 == blink led at 10Hz rate
					state = ACCESS_GRANTED;

					break;
				}

//				strcpy(log.uartMsg, "Wrong Pattern. ACCESS DENIED\r\n");
//				xQueueSend(logQueue, &log, 0);
//				break;

				if((((msg.sensor_lsb)&(~(1<<0))) != 0) || (((msg.sensor_msb)&(~(1<<3))) != 0)){
					strcpy(log.uartMsg, "ACCESS DENIED\r\n");
					xQueueSend(logQueue, &log, 0);

					xTaskNotify(ledTaskHandle, 0, eSetValueWithOverwrite);

					state = Wait_For_E0;
				}
			break;
		case(ACCESS_GRANTED):
				break;
		}

	}
}

void LogTask(void* pvParameters){
	LogMsg log;



	while(1){
		if(xQueueReceive(logQueue, &log, portMAX_DELAY) == pdPASS){
			char* ptr = log.uartMsg;
			int length = strlen(log.uartMsg);


			if(xSemaphoreTake(uartMutex, portMAX_DELAY) == pdTRUE){
				for(int i = 0; i<length; i++){
					uart_transmit(*ptr);
					ptr++;
				}

				logCount++;
				xSemaphoreGive(uartMutex);
			}

		}
	}
}

void LEDTask(void* pvParameters){
//	const TickType_t xDelay = 500/portTICK_PERIOD_MS;

	uint32_t ledState;


//	int x = 0;

	while(1){
		getNotifState = xTaskNotifyWait(0, 0, &ledState, portMAX_DELAY);

//		ledOnCount++;

		switch(ledState){

		case(0):
			HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, GPIO_PIN_RESET);
			break;

		case(1):
			HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, GPIO_PIN_SET);
			break;

		case(2):
			while(xTaskNotifyWait(0, 0, &ledState, 0) != pdPASS){
				HAL_GPIO_TogglePin(GPIOA, GPIO_PIN_5);
				vTaskDelay(pdMS_TO_TICKS(100));
			}
			break;
		}

	}
}

void TimerTask(void* pvParameters){
//
//	uint32_t notif_value; //used as just a dummy variable since the action when giving notification from isr is eNoAction, the notification value is not considered.
	LogMsg log;
	int count = 0;
	TickType_t startTime;

	startTime = xTaskGetTickCount();

	while(1){
		vTaskDelayUntil(&startTime, pdMS_TO_TICKS(30000)); //30 seconds

		xTaskNotifyGive(monitorTaskHandle);

//		ulTaskNotifyTake(pdTRUE, portMAX_DELAY); //the task gets blocked at this line if no notification has arrived. so the execution will halt here and won't reach count++ line till the task gets notified
//		count++;
//		snprintf(log.uartMsg, sizeof(log.uartMsg), "Time since hardware reset: %d s\r\n", count*3);
//		xQueueSend(logQueue, &log, 0);

	}
}

//watermark_sens, watermark_process, watermark_log, watermark_led, watermark_timer

void MonitorTask(void* pvParameters){
	TickType_t currentTime;
	LogMsg log;

	while(1){

		ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

		freeHeap = xPortGetFreeHeapSize();
		watermark_sens = uxTaskGetStackHighWaterMark(sensorTaskHandle);
		watermark_process = uxTaskGetStackHighWaterMark(processTaskHandle);
		watermark_log = uxTaskGetStackHighWaterMark(logTaskHandle);
		watermark_led = uxTaskGetStackHighWaterMark(ledTaskHandle);
		watermark_timer = uxTaskGetStackHighWaterMark(timerTaskHandle);

		currentTime = xTaskGetTickCount() / 1000; // in seconds
		strcpy(log.uartMsg, "------------------------------------------------------------------------------\r\n");
		if(xQueueSend(logQueue, &log, 0) != pdPASS){
			logQueueOverwriteCount++;
		}

		snprintf(log.uartMsg, sizeof(log.uartMsg), "\r\nTime since hardware reset: %d s\r\n", currentTime);
		if(xQueueSend(logQueue, &log, 0) != pdPASS){
			logQueueOverwriteCount++;
		}

		snprintf(log.uartMsg, sizeof(log.uartMsg), "FreeHeap = %lu\r\nWatermarks: SensorTask = %lu, ProcessTask = %lu, ",
														freeHeap, watermark_sens, watermark_process);
		if(xQueueSend(logQueue, &log, 0) != pdPASS){
			logQueueOverwriteCount++;
		}

		snprintf(log.uartMsg, sizeof(log.uartMsg), "LogTask = %lu,LEDTask = %lu, TimerTask = %lu\r\n",
													watermark_log, watermark_led, watermark_timer);
		if(xQueueSend(logQueue, &log, 0) != pdPASS){
			logQueueOverwriteCount++;
		}

		snprintf(log.uartMsg, sizeof(log.uartMsg), "i2cErrorCount = %lu, SensorQueueOverwriteCount = %lu,logQueueOverwriteCount = %lu\r\n",
													i2cErrorCount, SensorQueueOverwriteCount, logQueueOverwriteCount);

		if(xQueueSend(logQueue, &log, 0) != pdPASS){
			logQueueOverwriteCount++;
		}

		strcpy(log.uartMsg, "\r\n------------------------------------------------------------------------------\r\n");
		if(xQueueSend(logQueue, &log, 0) != pdPASS){
			logQueueOverwriteCount++;
		}
	}
}
//
//
//void TIM3_IRQHandler(void){
//
//	*(volatile uint32_t*)(0x40000410) &=~(1<<0);
//	BaseType_t xHigherPriorityTaskWoken = pdFALSE;
//
//	vTaskNotifyGiveFromISR(timerTaskHandle, &xHigherPriorityTaskWoken);
//
//	portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
//}



void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSIDiv = RCC_HSI_DIV1;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL.PLLM = RCC_PLLM_DIV1;
  RCC_OscInitStruct.PLL.PLLN = 8;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLR = RCC_PLLR_DIV2;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief I2C1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2C1_Init(void)
{

  /* USER CODE BEGIN I2C1_Init 0 */

  /* USER CODE END I2C1_Init 0 */

  /* USER CODE BEGIN I2C1_Init 1 */

  /* USER CODE END I2C1_Init 1 */
  hi2c1.Instance = I2C1;
  hi2c1.Init.Timing = 0x10B17DB5;
  hi2c1.Init.OwnAddress1 = 0;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.OwnAddress2Masks = I2C_OA2_NOMASK;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Analogue filter
  */
  if (HAL_I2CEx_ConfigAnalogFilter(&hi2c1, I2C_ANALOGFILTER_ENABLE) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Digital filter
  */
  if (HAL_I2CEx_ConfigDigitalFilter(&hi2c1, 0) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C1_Init 2 */

  /* USER CODE END I2C1_Init 2 */

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, GPIO_PIN_RESET);

  /*Configure GPIO pin : PA5 */
  GPIO_InitStruct.Pin = GPIO_PIN_5;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/* USER CODE BEGIN Header_StartDefaultTask */
/**
  * @brief  Function implementing the defaultTask thread.
  * @param  argument: Not used
  * @retval None
  */
/* USER CODE END Header_StartDefaultTask */
void StartDefaultTask(void *argument)
{
  /* USER CODE BEGIN 5 */
//  /* Infinite loop */
//  for(;;)
//  {
////    osDelay(1);
//	  HAL_GPIO_TogglePin(GPIOA, GPIO_PIN_5);
//	  osDelay(2000);
//  }
  /* USER CODE END 5 */
}

/**
  * @brief  Period elapsed callback in non blocking mode
  * @note   This function is called  when TIM6 interrupt took place, inside
  * HAL_TIM_IRQHandler(). It makes a direct call to HAL_IncTick() to increment
  * a global variable "uwTick" used as application time base.
  * @param  htim : TIM handle
  * @retval None
  */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  /* USER CODE BEGIN Callback 0 */

  /* USER CODE END Callback 0 */
  if (htim->Instance == TIM6)
  {
    HAL_IncTick();
  }
  /* USER CODE BEGIN Callback 1 */

  /* USER CODE END Callback 1 */
}

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
//	  HAL_GPIO_TogglePin(GPIOA, GPIO_PIN_5);
//	  HAL_Delay(800);
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
