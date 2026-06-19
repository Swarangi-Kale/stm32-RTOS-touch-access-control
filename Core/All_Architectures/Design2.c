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

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
I2C_HandleTypeDef hi2c1;

/* Definitions for defaultTask */
osThreadId_t defaultTaskHandle;
const osThreadAttr_t defaultTask_attributes = {
  .name = "defaultTask",
  .priority = (osPriority_t) osPriorityNormal,
  .stack_size = 128 * 4
};
/* USER CODE BEGIN PV */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_I2C1_Init(void);
void StartDefaultTask(void *argument);


//void i2c_init();
//void write_allRegs();
//void error_blink(void);
//int i2c_transfer(uint8_t, uint8_t);
//int i2c_read(uint8_t, uint8_t*);

void SensorTask(void *pvParameters);
void ProcessTask(void *argument);
void LogTask(void *pvParameters);
void LEDTask(void *pvParameters);
void TimerTask(void* pvParameters); ////   OR NAME IT "HeartbeatTask"
void MonitorTask(void* pvParameters);

QueueHandle_t sensorQueue;
QueueHandle_t alertQueue;
QueueHandle_t logQueue;

SemaphoreHandle_t uartMutex;

TaskHandle_t ledTaskHandle;
TaskHandle_t timerTaskHandle;
TaskHandle_t monitorTaskHandle;

typedef struct{ //should i also add the timestamp?
	char uartMsg[50];
}LogMsg;

typedef struct{
	uint8_t alertType;
	uint8_t value;
}AlertMsg;


typedef struct{
	uint8_t touch_info;
	int status;
	uint32_t timestamp;
}SensorMsg;

volatile uint32_t i2cErrorCount = 0;
volatile uint32_t QueueOverwriteCount = 0;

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






int main(void)
{

////////////////
	//initializATIONS
////////////////

  HAL_Init();

  SystemClock_Config();

//  MX_GPIO_Init();
  gpio_portA_init();

  //I2C functions called
//  MX_I2C1_Init();
  uart_init(64000000, 115200);
  i2c_init(0x10B17DB5);
//
//  uart_transmit('H');
//  uart_transmit('I');
//  uart_transmit('\r');
//  uart_transmit('\n');
//  tim3_polling_init();

  int y = 0;

//  tim3_interrupt_init();
  y=1;
  write_allRegs();

  y=1;



//  xTaskCreate(vLEDTask,
//		  	  "LED",
//			  128,
//			  NULL,
//			  1,
//			  NULL
//		  );

  sensorQueue = xQueueCreate(1, sizeof(SensorMsg));

  if(sensorQueue == NULL){
	  Error_Handler();
  }

  alertQueue = xQueueCreate(5, sizeof(AlertMsg));

  if(alertQueue == NULL){
	  Error_Handler();
  }

  logQueue = xQueueCreate(5, sizeof(LogMsg));

  if(logQueue == NULL){
	  Error_Handler();
  }

  if(xTaskCreate(SensorTask, "Sensor", 64, NULL, 2, NULL) != pdPASS){
	  Error_Handler();
  }

  if(xTaskCreate(ProcessTask,"Process",128,NULL, 3,NULL) != pdPASS){
	  Error_Handler();
  }

  if(xTaskCreate(LogTask, "Display", 128, NULL, 1, NULL) != pdPASS){
	  Error_Handler();
  }

//  freeHeap = xPortGetFreeHeapSize();
//  int x = 0;

  result = xTaskCreate(LEDTask, "LEDBlink", 128, NULL, 1, &ledTaskHandle);



  if(result != pdPASS){
	  i2cErrorCount = 999;   // easy debug marker
	  Error_Handler();
  }
  int x = 0;

  if(xTaskCreate(TimerTask, "Interrupt", 128, NULL, 2, &timerTaskHandle) != pdPASS){
	  Error_Handler();
  }

  if(xTaskCreate(MonitorTask, "Monitor", 128, NULL, 1, &monitorTaskHandle) != pdPASS){
	  Error_Handler();
  }

  debug = (uint32_t)timerTaskHandle;

  freeHeap = xPortGetFreeHeapSize();


  uartMutex = xSemaphoreCreateMutex();

  if(uartMutex == NULL){
	  Error_Handler();
  }

//  tim3_polling_init();
  tim3_interrupt_init();
  check_here = 1;
  vTaskStartScheduler();

  while (1)
  {

  }
}

void SensorTask(void* pvParameters){
	SensorMsg msg;
	watermark_sens = uxTaskGetStackHighWaterMark(NULL);

	while(1){
		msg.status = i2c_read(0x00, &msg.touch_info);

		if(msg.status != 0){
			i2cErrorCount++; //later add the function in another task of UART logging when this happens
			continue;
		}

		if(xQueueSend(sensorQueue, &msg, 0) != pdPASS){ //Why queue send timeout used is 0? what are the consequences? know the affect of different values of this in different systems.

			QueueOverwriteCount++;
			xQueueOverwrite(sensorQueue, &msg); // Drop the oldest data when the queue is full
		}

		sensorCount++;

		vTaskDelay(pdMS_TO_TICKS(2000)); // the number given in bracket is the duration in ms.
		//also, this function causes timing drift. use vTaskDelayUntil() instead
	}
}

void ProcessTask(void* argument){
	SensorMsg msg;
	LogMsg log; //is creating this instant here correct or should i create it inside the while loop?
	uint32_t ulvalue;
	watermark_process = uxTaskGetStackHighWaterMark(NULL);

	while(1){
		if(xQueueReceive(sensorQueue, &msg, portMAX_DELAY) == pdPASS){
			if(msg.status == 0){
						if((msg.touch_info) & 0x01){ // can do #define TOUCH_ELECTRODE_0   (1U << 0) and then if(msg.touch_info & TOUCH_ELECTRODE_0)
							ulvalue = 1;
							strcpy(log.uartMsg, "Touched!\r\n");
							xQueueSend(logQueue, &log, 0); //need too check if the buffer is full

							notifyState = xTaskNotify(ledTaskHandle, ulvalue, eSetValueWithOverwrite);
							notifySentCount++;

						}
						else{
							ulvalue = 0;
							strcpy(log.uartMsg, "Not Touched!\r\n");
							xQueueSend(logQueue, &log, 0);

							notifyState = xTaskNotify(ledTaskHandle, ulvalue, eSetValueWithOverwrite);

							notifySentCount++;
						}
					}

			processCount++;

			//		else{
			//			HAL_GPIO_TogglePin(GPIOA, GPIO_PIN_5);
			//		    vTaskDelay(pdMS_TO_TICKS(200)); // Don't use HAL_Delay(). It blocks the CPU
			//		}
		}
		else{} // what to write here?

	}
}

void LogTask(void* pvParameters){
	LogMsg log;

	watermark_log = uxTaskGetStackHighWaterMark(NULL);


	while(1){
		if(xQueueReceive(logQueue, &log, portMAX_DELAY) == pdPASS){
			char* ptr = log.uartMsg;
			int length = strlen(log.uartMsg);


			if(xSemaphoreTake(uartMutex, 0) == pdTRUE){
				for(int i = 0; i<length; i++){
					uart_transmit(*ptr);
					ptr++;
				}

				logCount++;
			}

			xSemaphoreGive(uartMutex);
		}
	}
}

void LEDTask(void* pvParameters){
	const TickType_t xDelay = 500/portTICK_PERIOD_MS;

	uint32_t ledState;


//	int x = 0;

	while(1){
		watermark_led = uxTaskGetStackHighWaterMark(ledTaskHandle);

		getNotifState = xTaskNotifyWait(0, 0, &ledState, portMAX_DELAY);
		ledOnCount++;

		if(ledState & 0x1){
			HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, GPIO_PIN_SET);

//			ledOnCount++;
		}else{
			HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, GPIO_PIN_RESET);

//			HAL_GPIO_TogglePin(GPIOA, GPIO_PIN_5);
//			vTaskDelay(xDelay);
		}

	}
}

void TimerTask(void* pvParameters){
//
//	uint32_t notif_value; //used as just a dummy variable since the action when giving notification from isr is eNoAction, the notification value is not considered.
	LogMsg log;
	int count = 0;

	watermark_timer = uxTaskGetStackHighWaterMark(timerTaskHandle);

	while(1){

		ulTaskNotifyTake(pdTRUE, portMAX_DELAY); //the task gets blocked at this line if no notification has arrived. so the execution will halt here and won't reach count++ line till the task gets notified
		count++;
		snprintf(log.uartMsg, sizeof(log.uartMsg), "Time since hardware reset: %d s\r\n", count*3);
		xQueueSend(logQueue, &log, 0);

	}
}

void MonitorTask(void* pvParameters){

}


void TIM3_IRQHandler(void){

	*(volatile uint32_t*)(0x40000410) &=~(1<<0);
	BaseType_t xHigherPriorityTaskWoken = pdFALSE;

	vTaskNotifyGiveFromISR(timerTaskHandle, &xHigherPriorityTaskWoken);

	portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}


/**
  * @brief System Clock Configuration
  * @retval None
  */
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
