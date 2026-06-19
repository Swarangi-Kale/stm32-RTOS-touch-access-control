/*
 * app_types.h
 *
 *  Created on: 19-Jun-2026
 *      Author: Swarangi
 */

#ifndef INC_APP_TYPES_H_
#define INC_APP_TYPES_H_

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"

/* -------------------------------------------------------------------------
 * LED notification values
 * ---------------------------------------------------------------------- */
typedef enum {
    LED_OFF   = 0,
    LED_ON    = 1,
    LED_BLINK = 2,
} LedCommand_t;

/* -------------------------------------------------------------------------
 * Inter-task message types
 * ---------------------------------------------------------------------- */
typedef struct {
    uint8_t  touch_lsb;
    uint8_t  touch_msb;
    uint32_t timestamp_ms;
} SensorMsg_t;

typedef struct {
    char text[100];
} LogMsg_t;

/* -------------------------------------------------------------------------
 * Touch state machine
 * ---------------------------------------------------------------------- */
typedef enum {
    STATE_WAIT_E0,
    STATE_WAIT_E11,
    STATE_ACCESS_GRANTED,
} TouchState_t;

/* -------------------------------------------------------------------------
 * RTOS object handle bundles
 * ---------------------------------------------------------------------- */
typedef struct {
    QueueHandle_t sensorQueue;
    QueueHandle_t logQueue;
} AppQueues_t;

typedef struct {
    SemaphoreHandle_t uartMutex;
} AppSemaphores_t;

typedef struct {
    TaskHandle_t sensorTaskHandle;
    TaskHandle_t processTaskHandle;
    TaskHandle_t logTaskHandle;
    TaskHandle_t ledTaskHandle;
    TaskHandle_t timerTaskHandle;
    TaskHandle_t monitorTaskHandle;
} AppTasks_t;

/* -------------------------------------------------------------------------
 * Extern declarations — instances live in main.c
 * ---------------------------------------------------------------------- */
extern AppTasks_t      appTasks;
extern AppQueues_t     appQueues;
extern AppSemaphores_t appSemaphores;

#endif /* INC_APP_TYPES_H_ */
