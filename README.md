# STM32G0 FreeRTOS Touch Access Control

A capacitive-touch access control system built on FreeRTOS and the STM32G070RB — six cooperating
tasks handle sensor polling, a two-electrode unlock sequence, LED feedback, serialized logging,
and periodic runtime health reporting, all synchronized with queues, a mutex, and direct task
notifications instead of a single monolithic loop.

Built with STM32CubeIDE / STM32CubeMX, on top of the FreeRTOS kernel (GCC ARM_CM0 port, heap_4
allocator).

---

## 1. Overview

The system watches a 12-electrode MPR121 capacitive touch sensor over I2C and unlocks (turns on
an LED, standing in for a lock/relay) only when two specific electrodes are touched in the correct
order and combination. Everything after the raw I2C read happens inside FreeRTOS: one task owns
the sensor, one task owns the unlock logic, one task owns the only UART on the board, and two more
tasks exist purely to make the system's own runtime health observable.

```
 I2C poll, 20 ms          sensorQueue           task notification (LED_ON/OFF/BLINK)
┌────────────┐  changed touch state  ┌─────────────┐  ─────────────────────────────►  ┌───────────┐
│ SensorTask │ ─────────────────────►│ ProcessTask │                                   │  LEDTask  │
│ (I2C, MPR121)                      │ (unlock FSM)│                                   │  (PA5)    │
└────────────┘                       └─────────────┘                                   └───────────┘
      │                                     │
      │ I2C error → LED_BLINK notification  │ log messages
      ▼                                     ▼
┌────────────┐                        logQueue
│  LEDTask   │◄───────────────────────────────────────────┐
└────────────┘                                             │
                                                             ▼
┌────────────┐  every 30 s   ┌──────────────┐         ┌───────────┐   uartMutex
│ TimerTask  │ ─notification─►│ MonitorTask  │──logs──►│  LogTask  │───────────► UART (115200)
│ (periodic) │               │ (heap/stack   │         │ (sole UART│
└────────────┘               │  watermarks)  │         │  owner)   │
                              └──────────────┘         └───────────┘
```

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

---

## 2. Task Architecture

| Task | Priority | Stack (words) | Blocking primitive | Responsibility |
|---|---|---|---|---|
| `SensorTask` | 3 | 128 | `vTaskDelayUntil` (20 ms) | Poll MPR121 over I2C; forward touch-state changes |
| `ProcessTask` | 3 | 192 | `xQueueReceive` (state-dependent timeout) | Unlock state machine, LED decisions, logging |
| `TimerTask` | 2 | 64 | `vTaskDelayUntil` (30 s) | Periodic trigger for `MonitorTask` |
| `LogTask` | 1 | 128 | `xQueueReceive` (`portMAX_DELAY`) | Sole UART writer, serializes all log output |
| `LEDTask` | 1 | 64 | `xTaskNotifyWait` | Drive PA5 from notification commands |
| `MonitorTask` | 1 | 128 | `ulTaskNotifyTake` | Report heap/stack/error diagnostics |

Priorities put the two time-critical, hardware-facing tasks (`SensorTask`, `ProcessTask`) above
everything else; `TimerTask` sits in between since it only needs to fire on schedule, not
instantly; logging, LED output, and diagnostics all run at the lowest priority since none of them
are on the critical path for detecting or reacting to a touch.

Stack sizes in `app_config.h` are not arbitrary — they're set from measured high-water marks
(`uxTaskGetStackHighWaterMark`, reported live by `MonitorTask`) plus a safety margin, and the
config file records the observed watermarks inline as a comment, including a specific reduction
(`STACK_PROCESS` cut from 256 to 192 words after the watermark showed 112 words consistently
free).

**Synchronization objects actually in use:**
- **`sensorQueue`** (depth 6, `SensorMsg_t`) — `SensorTask` → `ProcessTask`
- **`logQueue`** (depth 8, `LogMsg_t`) — `ProcessTask`/`MonitorTask` → `LogTask`
- **`uartMutex`** — held by `LogTask` around the UART write loop (100 ms timeout on acquire)
- **Direct task notifications** (not semaphores) for both the LED command channel
  (`xTaskNotify(..., eSetValueWithOverwrite)`, so a newer command always overrides a stale one)
  and the `TimerTask` → `MonitorTask` trigger (`xTaskNotifyGive` / `ulTaskNotifyTake`) — lighter
  weight than a binary semaphore for a single-writer, single-reader signal

---

## 3. Features

- **Two-electrode unlock sequence** (E0 then E11) implemented as an explicit state machine in
  `ProcessTask`, decoded directly from the MPR121's raw 12-bit touch bitmap (`E0` = bit 0 of the
  LSB register, `E11` = bit 3 of the MSB register).
- **State-dependent blocking timeout on a single `xQueueReceive` call** — rather than polling,
  `ProcessTask` blocks on the sensor queue with a timeout that changes with the current state:
  `portMAX_DELAY` while idle, a 2 s window to complete the sequence once E0 is touched, and a 3 s
  auto-revoke window once access is granted. One blocking call does the job of a timer plus a
  queue read.
- **Automatic access revocation** — `STATE_ACCESS_GRANTED` isn't latched; if no further event
  arrives within `ACCESS_GRANT_TIMEOUT_MS`, the queue read simply times out and the state machine
  revokes access and returns to idle on its own.
- **Wrong-electrode rejection** — touching anything other than E11 while waiting for the second
  electrode is explicitly detected and logged as "ACCESS DENIED", distinct from a timeout or an
  E0 release.
- **Change-triggered sensor forwarding** — `SensorTask` compares each new I2C read against the
  last-forwarded value and only queues an event on an actual bitmap change, keeping the queue and
  `ProcessTask` free of redundant work at the 50 Hz MPR121 sample rate.
- **I2C fault indication** — five consecutive I2C read failures trigger `LED_BLINK` as a visible
  fault indicator (distinct from a normal `LED_ON`/`LED_OFF`); the LED reverts automatically as
  soon as a read succeeds again.
- **Non-blocking, drop-counted queue sends** — both `sensorQueue` and `logQueue` are posted to
  with a zero-tick timeout; instead of ever blocking a producer task, a full queue increments a
  dedicated drop counter (`g_sensorQueueDropCount`, `g_logQueueDropCount`) that shows up in the
  health report.
- **Built-in runtime health reporting** — every 30 s, `MonitorTask` logs uptime, free heap
  (`xPortGetFreeHeapSize`), per-task stack high-water marks for all five other tasks, and the I2C
  error / queue drop counters — the same instrumentation that was used to size the stacks in the
  first place is left in the shipped firmware.
- **Serialized, mutex-protected UART access** — `LogTask` is the only task that ever touches the
  UART peripheral directly, so no other task needs to reason about interleaved output.

---

## 4. Design Highlights — The Unlock State Machine

| State | On matching event | On timeout / wrong input |
|---|---|---|
| `STATE_WAIT_E0` | E0 touched alone → `STATE_WAIT_E11` | (blocks indefinitely; no timeout) |
| `STATE_WAIT_E11` | E11 touched while E0 held → `STATE_ACCESS_GRANTED`, LED on | E0 released → reset to `STATE_WAIT_E0`; 2 s elapsed → reset; any other electrode touched → "ACCESS DENIED", LED off, reset |
| `STATE_ACCESS_GRANTED` | (no further transitions while granted) | 3 s elapsed → "Access revoked (timeout)", LED off, reset to `STATE_WAIT_E0` |

Every transition is logged with a timestamped message through `logQueue`, so the full sequence of
any unlock attempt — successful or not — is visible on the UART console in real time.

---

## 5. Hardware Used

- **MCU:** STM32G070RB, Cortex-M0+ (128 KB flash / 36 KB SRAM), configured for 64 MHz SYSCLK via
  the internal HSI + PLL (`RCC.HSI` → PLL, `PLLN=8`, `PLLP`/`PLLR = /2`)
- **Touch sensor:** MPR121 12-channel capacitive touch controller, I2C address `0x5A` (ADDR pin
  tied to GND), polled at 100 kHz I2C standard mode
- **Onboard LED:** PA5 (Nucleo-G070RB's user LED), push-pull output
- **UART:** USB-UART link (or the board's onboard ST-Link VCP) at 115200 baud for log output
- Two touch pads/wires connected to MPR121 electrodes **E0** and **E11**

---

## 6. Toolchain and Dependencies

- **STM32CubeIDE** (project generated from `FreeRTOS1.ioc` via STM32CubeMX)
- **FreeRTOS kernel** — GCC ARM_CM0 port, `heap_4` memory allocator, CMSIS-RTOS v2 wrapper
  generated but unused directly (tasks are created with the native FreeRTOS API in `main.c`, not
  through `app_freertos.c`, which remains CubeMX boilerplate)
- **ST HAL** for RCC/GPIO/TIM6 (used only as the HAL tick source) — regenerated from the `.ioc`,
  not committed to this repo (see below)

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

## 7. Build & Setup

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

## 8. Usage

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

## 9. Repository Structure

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

- **CubeIDE project metadata isn't committed.** `.project`/`.cproject`/`.settings/` are gitignored,
  so this repo can't be opened directly via *Import Existing Project* — it has to be regenerated
  from the `.ioc` and layered with this repo's `Core/` files (see *Build & Setup*). *Alternative:*
  commit a minimal `.project`/`.cproject` pair specifically so *Import* works out of the box,
  accepting that CubeMX regeneration might occasionally touch them.
- **No I2C interrupt or DMA path.** `SensorTask` reads the MPR121 with blocking I2C calls once
  every 20 ms; this is simple and currently fine at this poll rate, but ties up `SensorTask` for
  the duration of each transaction rather than yielding the CPU during the transfer.
- **`app_freertos.c` is dead code.** CubeMX generates it by default, but all RTOS objects and
  tasks are actually created in `main.c`. Worth either removing the file or documenting it as
  intentionally unused so a future reader doesn't go looking there for the task list.
- **No persistent access log or authentication beyond the electrode sequence.** There's no
  record of unlock attempts beyond the live UART stream, and the "credential" is a fixed
  two-electrode sequence with no way to change it without reflashing.
- **No demo capture yet.** A short terminal recording of a full unlock — E0 touch, E11 touch,
  LED on, auto-revoke — plus a photo of the MPR121 wiring would make the behavior immediately
  legible to someone skimming the repo.

---

## License

MIT — see `LICENSE`.
