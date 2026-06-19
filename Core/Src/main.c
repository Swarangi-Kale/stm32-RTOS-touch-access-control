
/**
 * @file    main.c
 * @brief   Capacitive touch access control system — STM32G0 / FreeRTOS
 *
 * System overview
 * ---------------
 *  SensorTask   — polls MPR121 touch sensor over I2C at 50 Hz and forwards
 *                 change events to ProcessTask via sensorQueue.
 *  ProcessTask  — implements the two-electrode unlock sequence (E0 then E11)
 *                 and drives LED state via task notifications.
 *  LogTask      — serialises all UART output; the only task that touches the
 *                 UART peripheral.
 *  LEDTask      — controls PA5 (onboard LED) in response to notifications.
 *  TimerTask    — fires every APP_MONITOR_INTERVAL_MS and wakes MonitorTask.
 *  MonitorTask  — prints a periodic health report (heap, stack watermarks,
 *                 diagnostic counters).
 */


#include "main.h"
#include "app_config.h"
#include "app_tasks.h"
#include "app_types.h"

#include <string.h>
#include <stdio.h>
#include <i2c/i2c.h>
#include <uart/uart.h>
#include <mpr121/mpr121.h>

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"




/* These are the actual definitions — memory is allocated here. */
AppTasks_t      appTasks      = {0};
AppQueues_t     appQueues     = {0};
AppSemaphores_t appSemaphores = {0};
/* =========================================================================
 * Diagnostic counters
 * — Written and read from different tasks; on Cortex-M0+ 32-bit aligned
 *   accesses are atomic, so no mutex is required for increment-only counters
 *   that are only ever read (not compare-and-act) from other tasks.
 * ========================================================================= */
volatile uint32_t g_i2cErrorCount;
volatile uint32_t g_sensorQueueDropCount;
volatile uint32_t g_logQueueDropCount;

/* =========================================================================
 * Forward declarations
 * ========================================================================= */
void SystemClock_Config(void);
static void GPIO_Init(void);

/** Helper — send a pre-formatted log message; drops silently if queue full. */
void log_send(LogMsg_t *);

/* =========================================================================
 * main
 * ========================================================================= */
int main(void)
{
    HAL_Init();
    SystemClock_Config();
    GPIO_Init();

    uart_init(SYSCLK_HZ, UART_BAUD);
    i2c_init(I2C_TIMING_100KHZ);
    mpr121_init();   /* Configure MPR121 touch thresholds and filters */

    /* --- Create queues -------------------------------------------------- */
    appQueues.sensorQueue = xQueueCreate(SENSOR_QUEUE_DEPTH, sizeof(SensorMsg_t));
    appQueues.logQueue    = xQueueCreate(LOG_QUEUE_DEPTH, sizeof(LogMsg_t));
    if ((appQueues.sensorQueue == NULL) || (appQueues.logQueue == NULL)) {
        Error_Handler();
    }

    /* --- Create synchronisation primitives ------------------------------ */
    appSemaphores.uartMutex = xSemaphoreCreateMutex();
    if (appSemaphores.uartMutex == NULL) {
        Error_Handler();
    }

    /* --- Create tasks --------------------------------------------------- */
    /* Tasks are listed in descending priority order for clarity. */
    if (xTaskCreate(SensorTask,  "Sensor",  STACK_SENSOR,  NULL, 3, &appTasks.sensorTaskHandle)  != pdPASS) { Error_Handler(); }
    if (xTaskCreate(ProcessTask, "Process", STACK_PROCESS, NULL, 3, &appTasks.processTaskHandle) != pdPASS) { Error_Handler(); }
    if (xTaskCreate(TimerTask,   "Timer",   STACK_TIMER,   NULL, 2, &appTasks.timerTaskHandle)   != pdPASS) { Error_Handler(); }
    if (xTaskCreate(LogTask,     "Log",     STACK_LOG,     NULL, 1, &appTasks.logTaskHandle)     != pdPASS) { Error_Handler(); }
    if (xTaskCreate(LEDTask,     "LED",     STACK_LED,     NULL, 1, &appTasks.ledTaskHandle)     != pdPASS) { Error_Handler(); }
    if (xTaskCreate(MonitorTask, "Monitor", STACK_MONITOR, NULL, 1, &appTasks.monitorTaskHandle) != pdPASS) { Error_Handler(); }

    vTaskStartScheduler();

    /* Should never reach here; scheduler does not return. */
    Error_Handler();
    return 0;
}

/* =========================================================================
 * Helper functions
 * ========================================================================= */

/**
 * @brief  Enqueues a log message. Increments drop counter if queue is full.
 */
void log_send(LogMsg_t *msg)
{
    if (xQueueSend(appQueues.logQueue, msg, 0) != pdPASS) {
        g_logQueueDropCount++;
    }
}


/* =========================================================================
 * HAL / BSP
 * ========================================================================= */

void SystemClock_Config(void)
{
    RCC_OscInitTypeDef RCC_OscInitStruct = {0};
    RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

    HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1);

    RCC_OscInitStruct.OscillatorType      = RCC_OSCILLATORTYPE_HSI;
    RCC_OscInitStruct.HSIState            = RCC_HSI_ON;
    RCC_OscInitStruct.HSIDiv              = RCC_HSI_DIV1;
    RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    RCC_OscInitStruct.PLL.PLLState        = RCC_PLL_ON;
    RCC_OscInitStruct.PLL.PLLSource       = RCC_PLLSOURCE_HSI;
    RCC_OscInitStruct.PLL.PLLM           = RCC_PLLM_DIV1;
    RCC_OscInitStruct.PLL.PLLN           = 8;
    RCC_OscInitStruct.PLL.PLLP           = RCC_PLLP_DIV2;
    RCC_OscInitStruct.PLL.PLLR           = RCC_PLLR_DIV2;
    if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK) { Error_Handler(); }

    RCC_ClkInitStruct.ClockType      = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1;
    RCC_ClkInitStruct.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
    RCC_ClkInitStruct.AHBCLKDivider  = RCC_SYSCLK_DIV1;
    RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
    if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK) { Error_Handler(); }
}

/**
 * @brief  Initialises PA5 as push-pull output (onboard LED on Nucleo-G0).
 */
static void GPIO_Init(void)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();

    GPIO_InitTypeDef gpio = {0};
    gpio.Pin   = GPIO_PIN_5;
    gpio.Mode  = GPIO_MODE_OUTPUT_PP;
    gpio.Pull  = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOA, &gpio);

    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, GPIO_PIN_RESET);
}

/* =========================================================================
 * HAL callbacks and error handler
 * ========================================================================= */

/** TIM6 is used as the HAL timebase source (configured by CubeMX). */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance == TIM6) {
        HAL_IncTick();
    }
}

void Error_Handler(void)
{
    __disable_irq();
    /* Trap here; attach a debugger or observe the LED state.
     * In a production build consider toggling an error LED or
     * triggering a watchdog reset. */
    while (1) { }
}

#ifdef USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line)
{
    (void)file;
    (void)line;
    Error_Handler();
}
#endif

