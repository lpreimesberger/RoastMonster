#pragma once
/**
 * @file pins_beanzilla.h
 * @brief Pins BeanzillaBoard adds to (or changes from) the Freenove FNK0104B map.
 *
 * SPDX-License-Identifier: PolyForm-Shield-1.0.0
 * Copyright (c) 2026 Beanzilla Coffee Worldwide LLC. All rights reserved.
 */

namespace beanzilla {
static constexpr int PIN_TC_SCK = 4, PIN_TC_MOSI = 5, PIN_TC_MISO = 6;
static constexpr int PIN_TC_CS1 = 7, PIN_TC_CS2 = 8;
static constexpr int PIN_PIEZO = 14, PIN_RGB_LED = 48, PIN_EXT_OUT = 21;
static constexpr int PIN_ENC_A = 41, PIN_ENC_B = 42, PIN_ENC_SW = 47;
static constexpr int PIN_I2C_SDA = 1, PIN_I2C_SCL = 2;
} // namespace beanzilla
