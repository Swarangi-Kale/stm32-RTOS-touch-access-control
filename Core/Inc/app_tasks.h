/*
 * app_tasks.h
 *
 *  Created on: 18-Jun-2026
 *      Author: Swarangi
 */

#ifndef INC_APP_TASKS_H_
#define INC_APP_TASKS_H_

/* Task entry points — defined in tasks.c, created in main.c */
void SensorTask  (void *arg);
void ProcessTask (void *arg);
void LogTask     (void *arg);
void LEDTask     (void *arg);
void TimerTask   (void *arg);
void MonitorTask (void *arg);

#endif /* INC_APP_TASKS_H_ */
