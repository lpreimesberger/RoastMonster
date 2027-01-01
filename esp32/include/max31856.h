#pragma once
/**
 * @file max31856.h
 * @brief MAX31856 thermocouple converter, K type, over an injected SPI bus.
 *
 * SPDX-License-Identifier: PolyForm-Shield-1.0.0
 * Copyright (c) 2026 Beanzilla Coffee Worldwide LLC. All rights reserved.
 */
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace bulletspy {

// Bus::transfer(buf, n) does one chip-select framed full-duplex SPI exchange in place.
template <typename Bus>
class Max31856 {
public:
    explicit Max31856(Bus& bus) : bus_(bus) {}

    bool begin() {
        write(0x00, 0x90);
        write(0x01, 0x03);
        uint8_t v = 0;
        read(0x01, &v, 1);
        present_ = (v == 0x03);
        return present_;
    }

    // Degrees C, or NAN if absent, open, or over/under voltage.
    float read_c() {
        if (!present_) return NAN;
        uint8_t b[4] = {0};                 // 0x0C..0x0E temperature, 0x0F fault status
        read(0x0C, b, 4);
        if (b[3] != 0) return NAN;
        int32_t raw = (int32_t(b[0]) << 16) | (int32_t(b[1]) << 8) | b[2];
        if (raw & 0x800000) raw -= 0x1000000;
        return (raw / 32) * 0.0078125f;
    }

private:
    void write(uint8_t reg, uint8_t val) {
        uint8_t b[2] = {uint8_t(reg | 0x80), val};
        bus_.transfer(b, 2);
    }
    void read(uint8_t reg, uint8_t* out, size_t n) {
        uint8_t b[8] = {reg};
        bus_.transfer(b, n + 1);
        for (size_t i = 0; i < n; ++i) out[i] = b[i + 1];
    }
    Bus& bus_;
    bool present_ = false;
};

} // namespace bulletspy
