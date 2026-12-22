#pragma once
/**
 * @file pins_fnk0104b.h
 * @brief Hardware Pinout for Freenove ESP32-S3 2.8" Touch Display (FNK0104B)
 *        - MCU: ESP32-S3 (16MB Flash, Native USB OTG)
 *        - Display: 2.8" 240x320 ILI9341 IPS SPI (320x240 landscape)
 *        - Touch: FT6336U Capacitive I2C (0x38)
 *        - Storage: MicroSD SD_MMC (1-bit)
 *
 * SPDX-License-Identifier: PolyForm-Shield-1.0.0
 * Copyright (c) 2026 Beanzilla Coffee Worldwide LLC. All rights reserved.
 * Required Notice: Copyright (c) 2026 Beanzilla Coffee Worldwide LLC. All rights reserved. Beanzilla, Beanzilla Coffee Worldwide, the Beanzilla Kaiju logo, and BulletSpy are trademarks of Beanzilla Coffee Worldwide LLC.
 */

#include <stdint.h>

namespace fnk0104b {

// --- 1. ILI9341 2.8" 240x320 TFT (4-Wire Hardware SPI, configured via TFT_eSPI) ---
static constexpr int PIN_TFT_MISO = 13;
static constexpr int PIN_TFT_MOSI = 11;
static constexpr int PIN_TFT_SCLK = 12;
static constexpr int PIN_TFT_CS   = 10;
static constexpr int PIN_TFT_DC   = 46;
static constexpr int PIN_TFT_RST  = -1;
static constexpr int PIN_TFT_BL   = 45;

static constexpr uint16_t TFT_LANDSCAPE_W = 320;
static constexpr uint16_t TFT_LANDSCAPE_H = 240;

// --- 2. Capacitive Touch Controller (FT6336U over I2C) ---
static constexpr int     PIN_TOUCH_SDA  = 16;
static constexpr int     PIN_TOUCH_SCL  = 15;
static constexpr int     PIN_TOUCH_INT  = 17;
static constexpr int     PIN_TOUCH_RST  = 18;
static constexpr uint8_t I2C_ADDR_TOUCH = 0x38;

// --- 3. Native USB OTG Interface (Aillio Bullet R1/R2 Host) ---
static constexpr int PIN_USB_DM = 19;
static constexpr int PIN_USB_DP = 20;

// --- 4. MicroSD Card Slot (1-Bit SD_MMC Mode) ---
static constexpr int PIN_SDMMC_CLK = 38;
static constexpr int PIN_SDMMC_CMD = 40;
static constexpr int PIN_SDMMC_D0  = 39;

// --- 5. Onboard Boot Button ---
static constexpr int PIN_BTN_BOOT = 0; // Active LOW

} // namespace fnk0104b
