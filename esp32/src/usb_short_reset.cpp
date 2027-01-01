/**
 * @file usb_short_reset.cpp
 * @brief Shortens the ESP-IDF USB host port reset so the Aillio Bullet R2 enumerates.
 *
 * SPDX-License-Identifier: PolyForm-Shield-1.0.0
 * Copyright (c) 2026 Beanzilla Coffee Worldwide LLC. All rights reserved.
 *
 * ESP-IDF 4.4 holds every port reset for 30 ms. After a reset that long the R2 takes about
 * 100 us to pull D+ up again, the host port sees a disconnect, and the driver logs
 * "HUB: Root port reset failed". Bench result on a real R2 (2027-01-01): 3 ms works;
 * 10, 30 and 120 ms all fail.
 *
 * The driver ships precompiled, so its timing cannot be configured. platformio.ini links with
 * --wrap=vTaskDelay, and only the driver's own 30 ms wait, made by the USB daemon task while
 * the port is in reset, is changed here. This is shorter than the 10 ms USB 2.0 asks for.
 */

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <soc/soc.h>

TaskHandle_t g_usb_daemon_task = nullptr;   // set by BulletUsbHost's daemon task

extern "C" void __real_vTaskDelay(TickType_t ticks);

extern "C" void __wrap_vTaskDelay(TickType_t ticks) {
    static constexpr uint32_t   REG_HCFG       = 0x60080400;   // USB OTG host configuration
    static constexpr uint32_t   REG_HPRT       = 0x60080440;   // USB OTG host port
    static constexpr uint32_t   HPRT_RESET     = 1u << 8;
    static constexpr TickType_t IDF_RESET_HOLD = pdMS_TO_TICKS(30);
    static constexpr TickType_t R2_RESET_HOLD  = pdMS_TO_TICKS(3);

    if (ticks == IDF_RESET_HOLD && g_usb_daemon_task != nullptr &&
        xTaskGetCurrentTaskHandle() == g_usb_daemon_task && (REG_READ(REG_HPRT) & HPRT_RESET)) {
        // Full/low-speed only, 48 MHz PHY clock. The driver sets the same once the port is enabled.
        REG_WRITE(REG_HCFG, (REG_READ(REG_HCFG) & ~3u) | 1u | (1u << 2));
        ticks = R2_RESET_HOLD;
    }
    __real_vTaskDelay(ticks);
}
