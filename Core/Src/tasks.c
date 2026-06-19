/*
 * tasks.c
 *
 *  Created on: 18-Jun-2026
 *      Author: Swarangi
 */

#include <i2c/i2c.h>
#include <uart/uart.h>
#include "app_tasks.h"
#include "app_config.h"
#include "app_types.h"

#include "main.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"

#include <string.h>
#include <stdio.h>


//extern the variables declared in main.c

extern volatile uint32_t g_i2cErrorCount;
extern volatile uint32_t g_sensorQueueDropCount;
extern volatile uint32_t g_logQueueDropCount;

/*extern the helper function from main.c*/
extern void log_send(LogMsg_t*);


/* =========================================================================
 * Task implementations
 * ========================================================================= */

/**
 * @brief  Polls the MPR121 at SENSOR_POLL_MS intervals.
 *
 * Only forwards a SensorMsg_t to sensorQueue when the touch bitmap actually
 * changes, to avoid flooding ProcessTask with redundant events.
 */
void SensorTask(void *arg)
{
    (void)arg;

    SensorMsg_t msg      = {0};
    uint8_t last_lsb     = 0;
    uint8_t last_msb     = 0;
    TickType_t wakeTime  = xTaskGetTickCount();

    while (1) {
        int err_lsb = i2c_read(0x00, &msg.touch_lsb);
        int err_msb = i2c_read(0x01, &msg.touch_msb);

        if ((err_lsb != 0) || (err_msb != 0)) {
            g_i2cErrorCount++;

            if (g_i2cErrorCount == I2C_ERROR_BLINK_THRESHOLD) {
                xTaskNotify(appTasks.ledTaskHandle, LED_BLINK, eSetValueWithOverwrite);
            }

            vTaskDelayUntil(&wakeTime, pdMS_TO_TICKS(SENSOR_POLL_MS));
            continue;
        }

        if (g_i2cErrorCount >= I2C_ERROR_BLINK_THRESHOLD) {
            xTaskNotify(appTasks.ledTaskHandle, LED_OFF, eSetValueWithOverwrite);
        }
        g_i2cErrorCount = 0;

        if ((msg.touch_lsb != last_lsb) || (msg.touch_msb != last_msb)) {
            msg.timestamp_ms = xTaskGetTickCount();

            if (xQueueSend(appQueues.sensorQueue, &msg, 0) != pdPASS) {
                g_sensorQueueDropCount++;
            }

            last_lsb = msg.touch_lsb;
            last_msb = msg.touch_msb;
        }

        vTaskDelayUntil(&wakeTime, pdMS_TO_TICKS(SENSOR_POLL_MS));
    }
}

/**
 * @brief  Implements the two-electrode unlock sequence.
 *
 * Sequence:
 *   1. E0 touched alone        → advance to STATE_WAIT_E11
 *   2. E11 touched while E0 held → ACCESS_GRANTED (LED on)
 *
 * Any wrong electrode in step 2, E0 release before E11, or timeout resets
 * the state machine to STATE_WAIT_E0.
 *
 * Access is automatically revoked after ACCESS_GRANT_TIMEOUT_MS.
 */
void ProcessTask(void *arg)
{
    (void)arg;

    SensorMsg_t  sensor;
    LogMsg_t     log;
    TouchState_t state   = STATE_WAIT_E0;
    TickType_t   timeout = portMAX_DELAY;

    snprintf(log.text, sizeof(log.text), "[Process] Task started\r\n");
    log_send(&log);

    while (1) {
        switch (state) {
            case STATE_WAIT_E0:        timeout = portMAX_DELAY;                            break;
            case STATE_WAIT_E11:       timeout = pdMS_TO_TICKS(TOUCH_SEQUENCE_TIMEOUT_MS); break;
            case STATE_ACCESS_GRANTED: timeout = pdMS_TO_TICKS(ACCESS_GRANT_TIMEOUT_MS);   break;
            default:                   timeout = portMAX_DELAY;                            break;
        }

        if (xQueueReceive(appQueues.sensorQueue, &sensor, timeout) != pdPASS) {
            if (state == STATE_WAIT_E11) {
                snprintf(log.text, sizeof(log.text), "[Process] Sequence timeout — reset\r\n");
                log_send(&log);
                state = STATE_WAIT_E0;
            } else if (state == STATE_ACCESS_GRANTED) {
                xTaskNotify(appTasks.ledTaskHandle, LED_OFF, eSetValueWithOverwrite);
                snprintf(log.text, sizeof(log.text), "[Process] Access revoked (timeout)\r\n");
                log_send(&log);
                state = STATE_WAIT_E0;
            }
            continue;
        }

        uint8_t e0  = (sensor.touch_lsb >> 0) & 0x01U;
        uint8_t e11 = (sensor.touch_msb >> 3) & 0x01U;

        switch (state) {

            case STATE_WAIT_E0:
                if ((e0 == 1U) && (e11 == 0U)) {
                    snprintf(log.text, sizeof(log.text),
                             "[Process] E0 touched at %lu ms\r\n", sensor.timestamp_ms);
                    log_send(&log);
                    state = STATE_WAIT_E11;
                }
                break;

            case STATE_WAIT_E11:
                if (e0 == 0U) {
                    snprintf(log.text, sizeof(log.text), "[Process] E0 released — reset\r\n");
                    log_send(&log);
                    state = STATE_WAIT_E0;
                    break;
                }

                if (e11 == 1U) {
                    snprintf(log.text, sizeof(log.text), "[Process] ACCESS GRANTED\r\n");
                    log_send(&log);
                    xTaskNotify(appTasks.ledTaskHandle, LED_ON, eSetValueWithOverwrite);
                    state = STATE_ACCESS_GRANTED;
                    break;
                }

                {
                    uint8_t wrong_lsb = sensor.touch_lsb & ~(1U << 0);
                    uint8_t wrong_msb = sensor.touch_msb & ~(1U << 3);
                    if ((wrong_lsb != 0U) || (wrong_msb != 0U)) {
                        snprintf(log.text, sizeof(log.text), "[Process] ACCESS DENIED (wrong electrode)\r\n");
                        log_send(&log);
                        xTaskNotify(appTasks.ledTaskHandle, LED_OFF, eSetValueWithOverwrite);
                        state = STATE_WAIT_E0;
                    }
                }
                break;

            case STATE_ACCESS_GRANTED:
                break;

            default:
                state = STATE_WAIT_E0;
                break;
        }
    }
}


/**
 * @brief  Serialises all UART output.
 *
 * The sole consumer of logQueue and the sole user of the UART peripheral.
 * Holding uartMutex is necessary only if other code paths (e.g. an assert
 * handler) also write to UART directly. Keep it to ensure forward safety.
 */
void LogTask(void *arg)
{
    (void)arg;

    LogMsg_t log;

    while (1) {
        if (xQueueReceive(appQueues.logQueue, &log, portMAX_DELAY) == pdPASS) {
            if (xSemaphoreTake(appSemaphores.uartMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
                const char *p = log.text;
                size_t len = strlen(log.text);
                for (size_t i = 0; i < len; i++) {
                    uart_transmit(*p++);
                }
                xSemaphoreGive(appSemaphores.uartMutex);
            }
        }
    }
}

/**
 * @brief  Controls the onboard LED (PA5) in response to task notifications.
 *
 * Notification values map to LedCommand_t:
 *   LED_OFF   (0) — LED off
 *   LED_ON    (1) — LED on solid
 *   LED_BLINK (2) — 5 Hz blink until next notification
 */
void LEDTask(void *arg)
{
    (void)arg;

    uint32_t command = LED_OFF;

    while (1) {
        xTaskNotifyWait(0x00, 0xFFFFFFFFUL, &command, portMAX_DELAY);

        switch ((LedCommand_t)command) {

            case LED_OFF:
                HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, GPIO_PIN_RESET);
                break;

            case LED_ON:
                HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, GPIO_PIN_SET);
                break;

            case LED_BLINK:
                while (xTaskNotifyWait(0x00, 0xFFFFFFFFUL, &command, 0) != pdPASS) {
                    HAL_GPIO_TogglePin(GPIOA, GPIO_PIN_5);
                    vTaskDelay(pdMS_TO_TICKS(100));
                }
                HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, GPIO_PIN_RESET);
                switch ((LedCommand_t)command) {
                    case LED_OFF: HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, GPIO_PIN_RESET); break;
                    case LED_ON:  HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, GPIO_PIN_SET);   break;
                    default: break;
                }
                break;

            default:
                HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, GPIO_PIN_RESET);
                break;
        }
    }
}

/**
 * @brief  Wakes MonitorTask every MONITOR_INTERVAL_MS using a direct
 *         task notification as a lightweight semaphore.
 */
void TimerTask(void *arg)
{
    (void)arg;

    TickType_t wakeTime = xTaskGetTickCount();

    while (1) {
        vTaskDelayUntil(&wakeTime, pdMS_TO_TICKS(MONITOR_INTERVAL_MS));
        xTaskNotifyGive(appTasks.monitorTaskHandle);
    }
}

/**
 * @brief  Prints a periodic health report to UART.
 *
 * Triggered by TimerTask every MONITOR_INTERVAL_MS. Reports heap usage,
 * per-task stack watermarks, and diagnostic counters. Useful for spotting
 * stack overflows and queue drops during integration testing.
 */
void MonitorTask(void *arg)
{
    (void)arg;

    LogMsg_t log;

    while (1) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        size_t      freeHeap   = xPortGetFreeHeapSize();
        UBaseType_t wm_sensor  = uxTaskGetStackHighWaterMark(appTasks.sensorTaskHandle);
        UBaseType_t wm_process = uxTaskGetStackHighWaterMark(appTasks.processTaskHandle);
        UBaseType_t wm_log     = uxTaskGetStackHighWaterMark(appTasks.logTaskHandle);
        UBaseType_t wm_led     = uxTaskGetStackHighWaterMark(appTasks.ledTaskHandle);
        UBaseType_t wm_timer   = uxTaskGetStackHighWaterMark(appTasks.timerTaskHandle);
        uint32_t    uptime_s   = xTaskGetTickCount() / configTICK_RATE_HZ;

        snprintf(log.text, sizeof(log.text), "\r\n--- Health Report (uptime: %lu s) ---\r\n", uptime_s);
        log_send(&log);

        snprintf(log.text, sizeof(log.text), "Free heap: %u bytes\r\n", (unsigned)freeHeap);
        log_send(&log);

        snprintf(log.text, sizeof(log.text),
                 "Stack watermarks (words): Sensor=%u Process=%u Log=%u LED=%u Timer=%u\r\n",
                 (unsigned)wm_sensor, (unsigned)wm_process,
                 (unsigned)wm_log,    (unsigned)wm_led, (unsigned)wm_timer);
        log_send(&log);

        snprintf(log.text, sizeof(log.text),
                 "I2C errors: %lu  SensorQ drops: %lu  LogQ drops: %lu\r\n",
                 g_i2cErrorCount, g_sensorQueueDropCount, g_logQueueDropCount);
        log_send(&log);

        snprintf(log.text, sizeof(log.text), "--- End Report ---\r\n\r\n");
        log_send(&log);
    }
}


