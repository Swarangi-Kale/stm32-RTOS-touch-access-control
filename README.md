# STM32G0 FreeRTOS Touch Access Control

**A capacitive-touch access control system built on FreeRTOS and the STM32G070RB.**

Built with STM32CubeIDE / STM32CubeMX, on top of the FreeRTOS kernel, without using the
CMSIS-RTOS v2 wrapper (middleware) — to build familiarity with FreeRTOS syntax directly — and
without using HAL functions.

---

## 1. Overview

The system watches a 12-electrode MPR121 capacitive touch sensor over I2C and unlocks (turns on
an LED, standing in for a lock/relay) only when two specific electrodes are touched in the correct
order and combination. Everything after the raw I2C read happens inside FreeRTOS: one task owns
the sensor, one task owns the unlock logic, one task owns the only UART on the board, and two more
tasks exist purely to make the system's own runtime health observable.

```
 I2C poll, 20 ms     sensorQueue                          task notification
┌────────────┐  changed touch state  ┌─────────────┐     (LED_ON/OFF/BLINK)         ┌───────────┐
│ SensorTask │ ─────────────────────►│ ProcessTask │ ─────────────────────────────► │  LEDTask  │
│ (I2C, MPR121)                      │ (unlock FSM)│                                │  (PA5)    │
└────────────┘                       └─────────────┘                                └───────────┘
      │                                     │
      │ I2C error → LED_BLINK notification  │ log messages
      ▼                                     ▼
┌────────────┐                        logQueue
│  LEDTask   │◄───────────────────────────────────────────┐
└────────────┘                                            │
                                                          ▼
┌────────────┐  every 30 s    ┌──────────────┐         ┌───────────┐   uartMutex
│ TimerTask  │ ─notification─►│ MonitorTask  │──logs──►│  LogTask  │───────────► UART (115200)
│ (periodic) │                │ (heap/stack  │         │ (sole UART│
└────────────┘                │  watermarks) │         │  owner)   │
                              └──────────────┘         └───────────┘
```

- Communication with the MPR121 sensor was established over I2C via raw bare-metal register
  manipulation.
- Six tasks were implemented: `SensorTask`, `ProcessTask`, `LogTask`, `LEDTask`, `TimerTask`, and
  `MonitorTask`.
- A state machine was implemented to handle the two-electrode unlock pattern.
- Synchronization objects (queues, a mutex, and direct task notifications) were implemented to
  coordinate the tasks instead of a single monolithic loop.

---

## 2. Task Description and Architecture

- **`SensorTask`** polls the MPR121 over I2C every 20 ms and only forwards an event to
  `ProcessTask` when the 12-bit touch bitmap actually changes — no polling noise reaches the state
  machine.
- **`ProcessTask`** owns the unlock state machine (below) and is the only task that decides LED
  state or writes a "meaningful" log line.
- **`LogTask`** is the sole owner of the UART peripheral; every other task reaches it only by
  posting to `logQueue`.
- **`LEDTask`** turns task notifications (`LED_OFF` / `LED_ON` / `LED_BLINK`) into actual GPIO
  writes on PA5.
- **`TimerTask`** exists for one reason: wake `MonitorTask` on a fixed period without either task
  having to manage its own timing.
- **`MonitorTask`** reports free heap, per-task stack high-water marks, and I2C/queue error
  counters over UART — the system's own built-in instrumentation.

| Task | Priority | Stack (words) | Blocking primitive | Responsibility |
|---|---|---|---|---|
| `SensorTask` | 3 | 128 | `vTaskDelayUntil` (20 ms) | Poll MPR121 over I2C; forward touch-state changes |
| `ProcessTask` | 3 | 192 | `xQueueReceive` (state-dependent timeout) | Unlock state machine, LED decisions, logging |
| `TimerTask` | 2 | 64 | `vTaskDelayUntil` (30 s) | Periodic trigger for `MonitorTask` |
| `LogTask` | 1 | 128 | `xQueueReceive` (`portMAX_DELAY`) | Sole UART writer, serializes all log output |
| `LEDTask` | 1 | 64 | `xTaskNotifyWait` | Drive PA5 from notification commands |
| `MonitorTask` | 1 | 128 | `ulTaskNotifyTake` | Report heap/stack/error diagnostics |

- Higher the value of the priority number, greater is its priority — 3 has the highest priority
  and 1 has the lowest.
- `SensorTask` and `ProcessTask` are given the highest priority since they majorly handle the
  sensor read and unlock procedure. `TimerTask`, used for the health monitor trigger, is one
  priority level below since it only needs to trigger every few seconds and hence has a lower
  resolution requirement.
- `LogTask`, `LEDTask`, and `MonitorTask` are all kept at the lowest priority.
- Stack sizes are selected according to the stack requirement of each task via a base estimation,
  then tweaked via trial and error.

**Synchronization objects actually in use:**

Since the tasks share data and hardware (sensor events, log output, the UART peripheral) instead
of running in a single loop, synchronization objects are needed to pass data between tasks and
protect shared resources safely.

- **`sensorQueue`** (depth 6, `SensorMsg_t`) — `SensorTask` → `ProcessTask`
- **`logQueue`** (depth 8, `LogMsg_t`) — `ProcessTask`/`MonitorTask` → `LogTask`
- **`uartMutex`** — held by `LogTask` around the UART write loop (100 ms timeout on acquire)
- **Task notification** — used by **LED command channel** & by **TimerTask** to trigger **MonitorTask**

---

## 3. Design Highlights — The Unlock State Machine

| State | On matching event | On timeout / wrong input |
|---|---|---|
| `STATE_WAIT_E0` | E0 touched alone → `STATE_WAIT_E11` | (blocks indefinitely; no timeout) |
| `STATE_WAIT_E11` | E11 touched while E0 held → `STATE_ACCESS_GRANTED`, LED on | E0 released → reset to `STATE_WAIT_E0`; 2 s elapsed → reset; any other electrode touched → "ACCESS DENIED", LED off, reset |
| `STATE_ACCESS_GRANTED` | (no further transitions while granted) | 3 s elapsed → "Access revoked (timeout)", LED off, reset to `STATE_WAIT_E0` |

Every transition is logged with a timestamped message through `logQueue`, so the full sequence of
any unlock attempt — successful or not — is visible on the UART console in real time.

---

## 4. Hardware Used

- **MCU:** STM32G070RB, Cortex-M0+ (128 KB flash / 36 KB SRAM)
- **MPR121:** 12-channel capacitive touch controller
- **USB-A to Micro_USB** cable
- **Jumper wires** to connect MPR121 to the STM32

---

## 5. Toolchain and Dependencies

- **STM32CubeIDE** (project generated from `FreeRTOS1.ioc` via STM32CubeMX)
- **FreeRTOS kernel**

> **Generated files are intentionally excluded from version control** (`.gitignore`): the
> `Drivers/` (HAL + CMSIS), `Middlewares/` (FreeRTOS), `Startup/`, and a few CubeMX-owned files
> (`system_stm32g0xx.c`, `syscalls.c`, `sysmem.c`) are all regenerated from `FreeRTOS1.ioc` rather
> than hand-edited, so only the actual application code is version-controlled. **CubeIDE's own
> project metadata (`.project`, `.cproject`, `.settings/`) is also excluded** — see *Build & Setup*
> below for how to regenerate a working project from what's committed here.

> Shared low-level drivers (i2c/, uart/, mpr121/) live in Common_Drivers/ at the repo root. In CubeIDE
> Common_Drivers needs to be added as an include path in the project's C/C++ Build settings (since .cproject isn't
> committed — see the note above) — a fresh regenerated project won't pick it up automatically

---

## 6. Build & Setup

Since `.project`/`.cproject` aren't committed (see above), the intended workflow is to regenerate
the CubeIDE project shell from the `.ioc` and layer this repo's application code on top:

1. Open **STM32CubeIDE** → **File → New → STM32 Project From an Existing STM32CubeMX
   Configuration File (.ioc)** → select `FreeRTOS1.ioc`. This generates a fresh project with
   `Drivers/`, `Middlewares/`, `Startup/`, and default `Core/` files for the STM32G070RB.
2. Replace the generated `Core/Inc` and `Core/Src` with this repo's versions (`app_config.h`,
   `app_types.h`, `app_tasks.h`, `tasks.c`, `main.c`, and the rest), and copy in
   `STM32G070RBTX_FLASH.ld` if CubeIDE didn't already generate an equivalent linker script.
3. Build (**Project → Build**) and flash (**Run → Debug** or **Run → Run**) via the onboard
   ST-Link.

---

## 7. Usage

1. Wire the MPR121 breakout to the MCU's I2C1 pins and connect touch pads/wires to electrodes
   **E0** and **E11**.
2. Open a serial terminal on the UART port at **115200 baud, 8N1**.
3. Power on / reset the board. `ProcessTask` logs `[Process] Task started`.
4. **To unlock:** touch and hold **E0**, then, while still holding E0, touch **E11**. The console
   logs each transition (`E0 touched...`, `ACCESS GRANTED`) and the onboard LED (PA5) turns on.
5. Access auto-revokes after 3 seconds (`ACCESS_GRANT_TIMEOUT_MS`) — the LED turns off and the
   console logs `Access revoked (timeout)`.
6. Touching the wrong second electrode, releasing E0 too early, or taking longer than 2 seconds
   between E0 and E11 all reset the sequence back to idle, each with a distinct logged reason.
7. Every 30 seconds, regardless of unlock activity, a health report prints uptime, free heap,
   per-task stack watermarks, and I2C/queue error counters — useful for confirming the system is
   still healthy during longer test runs.

---

## 8. Repository Structure

```
stm32-RTOS-touch-access-control/
├── FreeRTOS1.ioc                     # STM32CubeMX config — source of truth for peripherals/kernel
├── STM32G070RBTX_FLASH.ld            # Linker script (128 KB flash / 36 KB SRAM)
├── Core/
│   ├── Inc/
│   │   ├── app_config.h              # Timing, thresholds, stack sizes, queue depths
│   │   ├── app_types.h               # Message structs, state enum, RTOS handle bundles
│   │   ├── app_tasks.h               # Task entry-point declarations
│   │   ├── FreeRTOSConfig.h          # Kernel config (preemptive, heap_4, 1 ms tick, mutexes on)
│   │   ├── main.h / stm32g0xx_it.h / stm32g0xx_hal_conf.h
│   └── Src/
│       ├── main.c                    # Clock/GPIO init, RTOS object + task creation, HAL glue
│       ├── tasks.c                   # All six task implementations
│       ├── app_freertos.c            # CubeMX FreeRTOS boilerplate (unused — see §6)
│       ├── stm32g0xx_it.c            # NMI / HardFault / TIM6 IRQ handlers
│       └── stm32g0xx_hal_msp.c / stm32g0xx_hal_timebase_tim.c
├── Common_Drivers/                   # Shared drivers: i2c/, uart/, mpr121/ (used)
└── (Drivers/, Middlewares/, Startup/ — generated from the .ioc, gitignored; see §6)
```

---

## References

- [FreeRTOS kernel documentation](https://www.freertos.org/Documentation/RTOS_book.html)
- RM0454 — STM32G0x0 reference manual (I2C, GPIO, RCC/PLL configuration)
- MPR121 datasheet (NXP/Freescale) — 12-channel capacitive touch controller, I2C register map

---

## Known Limitations & Future Improvements

- **No I2C interrupt or DMA path.** `SensorTask` reads the MPR121 with blocking I2C calls once
  every 20 ms; this is simple and currently fine at this poll rate, but ties up `SensorTask` for
  the duration of each transaction rather than yielding the CPU during the transfer.
- **No persistent access log or authentication beyond the electrode sequence.** There's no
  record of unlock attempts beyond the live UART stream, and the "credential" is a fixed
  two-electrode sequence with no way to change it without reflashing.

---

## License

MIT — see `LICENSE`.
