#pragma once
/**
 * @file tft_display.h
 * @brief 320x240 Color ILI9341 TFT + FT6336U Capacitive Touch UI for BulletSpy
 *        on the Freenove ESP32-S3 2.8" Touch Display (FNK0104B).
 *
 * SPDX-License-Identifier: PolyForm-Shield-1.0.0
 * Copyright (c) 2026 Beanzilla Coffee Worldwide LLC. All rights reserved.
 * Required Notice: Copyright (c) 2026 Beanzilla Coffee Worldwide LLC. All rights reserved. Beanzilla, Beanzilla Coffee Worldwide, the Beanzilla Kaiju logo, and BulletSpy are trademarks of Beanzilla Coffee Worldwide LLC.
 */

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "bullet_protocol.h"
#include "pins_fnk0104b.h"

#ifdef ARDUINO
#include <Arduino.h>
#include <TFT_eSPI.h>
#include <Wire.h>
#endif

namespace bulletspy {

enum class TouchAction : uint8_t {
    NONE = 0,
    DISMISS_AP,
    PRS,
    HEATER_DOWN,
    HEATER_UP,
    FAN_DOWN,
    FAN_UP,
    DRUM_DOWN,
    DRUM_UP
};

class TftDisplay {
public:
    static constexpr uint16_t WIDTH  = fnk0104b::TFT_LANDSCAPE_W; // 320
    static constexpr uint16_t HEIGHT = fnk0104b::TFT_LANDSCAPE_H; // 240

    void begin() {
#ifdef ARDUINO
        tft_.init();
        tft_.setRotation(1); // 320x240 landscape
        tft_.fillScreen(COL_BG);

        // Initialize FT6336U capacitive touch on Wire1
        pinMode(fnk0104b::PIN_TOUCH_RST, OUTPUT);
        digitalWrite(fnk0104b::PIN_TOUCH_RST, LOW);
        delay(10);
        digitalWrite(fnk0104b::PIN_TOUCH_RST, HIGH);
        delay(50);

        Wire1.begin(fnk0104b::PIN_TOUCH_SDA, fnk0104b::PIN_TOUCH_SCL, 400000);
        Wire1.beginTransmission(fnk0104b::I2C_ADDR_TOUCH);
        touch_ready_ = (Wire1.endTransmission() == 0);
        if (touch_ready_) {
            // Set active polling mode
            Wire1.beginTransmission(fnk0104b::I2C_ADDR_TOUCH);
            Wire1.write(0xA4);
            Wire1.write(0x00);
            Wire1.endTransmission();
        }
#endif
    }

    bool is_touch_ready() const { return touch_ready_; }

    void render_boot_splash(const char* status_line) {
#ifdef ARDUINO
        last_screen_ = ScreenMode::SPLASH;
        tft_.fillScreen(COL_BG);

        // Header accent bar
        tft_.fillRect(0, 0, WIDTH, 6, COL_EMERALD);

        tft_.setTextDatum(MC_DATUM);
        tft_.setTextColor(COL_EMERALD, COL_BG);
        tft_.drawString("BEANZILLA", WIDTH / 2, 58, 4);

        tft_.setTextColor(COL_TEXT, COL_BG);
        tft_.drawString("BULLET SPY", WIDTH / 2, 96, 4);

        tft_.setTextColor(COL_MUTED, COL_BG);
        tft_.drawString("AILLIO R1 / R2 TELEMETRY", WIDTH / 2, 128, 2);

        // Status pill
        tft_.fillRoundRect(16, 162, WIDTH - 32, 42, 6, COL_CARD);
        tft_.drawRoundRect(16, 162, WIDTH - 32, 42, 6, COL_BORDER);
        tft_.setTextColor(COL_AMBER, COL_CARD);
        tft_.drawString(status_line ? status_line : "INITIALIZING...", WIDTH / 2, 183, 2);

        tft_.setTextColor(COL_MUTED, COL_BG);
        tft_.drawString("MIT AillioLib // FNK0104B", WIDTH / 2, 224, 1);
        tft_.setTextDatum(TL_DATUM);
#else
        (void)status_line;
#endif
    }

    void render_dashboard(const BulletState& st, const char* net_badge, bool show_ap_banner,
                          const char* ap_ssid = "BulletSpy-Setup", const char* code = "") {
#ifdef ARDUINO
        const bool is_waiting = (std::strcmp(st.mode, "WAITING_USB") == 0);
        const bool state_changed = (last_screen_ != ScreenMode::DASHBOARD ||
                                    prev_ap_banner_ != show_ap_banner ||
                                    prev_waiting_ != is_waiting ||
                                    prev_allow_write_ != st.allow_write);
        if (state_changed) {
            tft_.fillScreen(COL_BG);
            draw_static_chrome(st.allow_write);
            last_screen_    = ScreenMode::DASHBOARD;
            prev_ap_banner_ = show_ap_banner;
            prev_waiting_   = is_waiting;
            prev_allow_write_ = st.allow_write;
            prev_usb_status_[0] = '\0';
        }

        // --- 1. Top Header Bar (y=0..24) ---
        const bool is_live = (std::strcmp(st.mode, "LIVE_USB") == 0);
        const uint16_t mode_col = is_live ? COL_EMERALD : (is_waiting ? COL_MUTED : COL_AMBER);
        const char* mode_txt    = is_live ? "LIVE" : (is_waiting ? "WAIT" : "DEMO");

        tft_.fillRoundRect(4, 3, 42, 18, 4, mode_col);
        tft_.setTextDatum(MC_DATUM);
        tft_.setTextColor(COL_BG, mode_col);
        tft_.drawString(mode_txt, 25, 12, 2);

        tft_.setTextColor(COL_TEXT, COL_HDR);
        tft_.setTextPadding(64);
        tft_.drawString(st.roast_clock, 118, 12, 2);

        tft_.setTextDatum(MR_DATUM);
        tft_.setTextColor(COL_CYAN, COL_HDR);
        tft_.setTextPadding(144);
        tft_.drawString(net_badge ? net_badge : "NO WIFI", WIDTH - 6, 7, 1);
        char code_line[24];
        std::snprintf(code_line, sizeof(code_line), "CODE %s", code ? code : "");
        tft_.setTextColor(COL_TEXT, COL_HDR);
        tft_.drawString(code_line, WIDTH - 6, 17, 1);
        tft_.setTextPadding(0);
        tft_.setTextDatum(TL_DATUM);

        // --- 2. Stage & ETA Row (y=26..48) ---
        const uint16_t stage_col = parse_hex_color(st.roast_stage_color);
        tft_.fillRoundRect(4, 27, 176, 18, 4, stage_col);
        tft_.setTextDatum(MC_DATUM);
        tft_.setTextColor(COL_BG, stage_col);
        tft_.drawString(st.roast_stage_short, 92, 36, 2);

        tft_.setTextDatum(MR_DATUM);
        tft_.setTextColor(COL_TEXT, COL_BG);
        tft_.setTextPadding(128);
        char eta_buf[48];
        if (is_live) {
            std::snprintf(eta_buf, sizeof(eta_buf), "ETA %s  %s", st.eta_drop_str, st.cycle);
        } else {
            std::snprintf(eta_buf, sizeof(eta_buf), "%s", st.usb_status);
        }
        tft_.drawString(eta_buf, WIDTH - 6, 36, 2);
        tft_.setTextPadding(0);
        tft_.setTextDatum(TL_DATUM);

        // Progress bar (y=47..50)
        int prog_w = static_cast<int>((st.roast_progress_pct / 100.0f) * (WIDTH - 8));
        if (prog_w < 0) prog_w = 0;
        if (prog_w > WIDTH - 8) prog_w = WIDTH - 8;
        tft_.fillRect(4, 47, WIDTH - 8, 3, COL_CARD);
        if (prog_w > 0) {
            tft_.fillRect(4, 47, prog_w, 3, stage_col);
        }

        if (!show_ap_banner && !is_waiting) {
            // --- 3. Telemetry Cards (y=54..128) ---
            char buf[32];
            // Left Card: Bean Temp + RoR
            tft_.setTextColor(COL_MUTED, COL_CARD);
            tft_.drawString("BEAN TEMP", 10, 58, 1);
            std::snprintf(buf, sizeof(buf), "%.1fC", st.bean_temp_c);
            tft_.setTextColor(COL_ORANGE, COL_CARD);
            tft_.setTextPadding(140);
            tft_.drawString(buf, 10, 72, 4);

            std::snprintf(buf, sizeof(buf), "RoR %+.1f C/m", st.bean_ror_c_min);
            tft_.setTextColor(st.bean_ror_c_min >= 0.0f ? COL_EMERALD : COL_CYAN, COL_CARD);
            tft_.setTextPadding(140);
            tft_.drawString(buf, 10, 104, 2);

            // Right Card: IBTS Drum + Target / Exhaust
            tft_.setTextColor(COL_MUTED, COL_CARD);
            tft_.drawString("IBTS DRUM", 170, 58, 1);
            std::snprintf(buf, sizeof(buf), "%.1fC", st.drum_temp_ibts_c);
            tft_.setTextColor(COL_CYAN, COL_CARD);
            tft_.setTextPadding(140);
            tft_.drawString(buf, 170, 72, 4);

            std::snprintf(buf, sizeof(buf), "Drop %.0fC | Exh %.0fC", st.target_drop_c, st.exhaust_temp_c);
            tft_.setTextColor(COL_TEXT, COL_CARD);
            tft_.setTextPadding(140);
            tft_.drawString(buf, 170, 104, 2);
            tft_.setTextPadding(0);

#ifdef BOARD_BEANZILLA
            auto probe = [this](const char* label, float v, int right_x) {
                char s[20];
                if (std::isnan(v)) std::snprintf(s, sizeof(s), "%s ---", label);
                else               std::snprintf(s, sizeof(s), "%s %.1fC", label, v);
                tft_.setTextDatum(TR_DATUM);
                tft_.setTextColor(COL_TEXT, COL_CARD);
                tft_.setTextPadding(72);
                tft_.drawString(s, right_x, 58, 1);
                tft_.setTextPadding(0);
                tft_.setTextDatum(TL_DATUM);
            };
            probe("BT", st.probe_bt_c, 152);
            probe("ET", st.probe_et_c, 310);
#endif

            // --- 4. Sparkline Chart (y=132..184) ---
            draw_chart(st);
        }

        // --- 5. Bottom Touch Controls (y=190..236) ---
        draw_control_values(st);

        // --- 6. Unplugged Roaster Prompt or AP Setup Overlay (drawn once per transition) ---
        if (show_ap_banner) {
            if (state_changed) {
                tft_.fillRoundRect(16, 60, WIDTH - 32, 120, 8, COL_HDR);
                tft_.drawRoundRect(16, 60, WIDTH - 32, 120, 8, COL_AMBER);
                tft_.setTextDatum(MC_DATUM);
                tft_.setTextColor(COL_AMBER, COL_HDR);
                tft_.drawString("WI-FI SETUP MODE", WIDTH / 2, 76, 2);
                tft_.setTextColor(COL_TEXT, COL_HDR);
                char ap_line[48];
                std::snprintf(ap_line, sizeof(ap_line), "Join AP: %s", ap_ssid ? ap_ssid : "BulletSpy-Setup");
                tft_.drawString(ap_line, WIDTH / 2, 98, 2);
                tft_.setTextColor(COL_CYAN, COL_HDR);
                tft_.drawString("Open http://192.168.4.1", WIDTH / 2, 118, 2);
                tft_.setTextColor(COL_TEXT, COL_HDR);
                tft_.drawString(code_line, WIDTH / 2, 140, 2);
                tft_.setTextColor(COL_EMERALD, COL_HDR);
                tft_.drawString("[ TAP ANYWHERE TO DISMISS ]", WIDTH / 2, 164, 2);
                tft_.setTextDatum(TL_DATUM);
            }
        } else if (is_waiting) {
            if (state_changed) {
                tft_.fillRoundRect(14, 62, WIDTH - 28, 114, 8, COL_HDR);
                tft_.drawRoundRect(14, 62, WIDTH - 28, 114, 8, COL_CYAN);
                tft_.setTextDatum(MC_DATUM);
                tft_.setTextColor(COL_CYAN, COL_HDR);
                tft_.drawString("NO ROASTER DETECTED", WIDTH / 2, 86, 2);
                tft_.setTextColor(COL_TEXT, COL_HDR);
                tft_.drawString("Attach Aillio Bullet via", WIDTH / 2, 112, 2);
#ifdef BOARD_BEANZILLA
                tft_.drawString("the ROASTER USB-C port", WIDTH / 2, 132, 2);
#else
                tft_.drawString("USB Y-Cable to begin", WIDTH / 2, 132, 2);
#endif
                tft_.setTextDatum(TL_DATUM);
            }
            if (state_changed || std::strcmp(prev_usb_status_, st.usb_status) != 0) {
                std::snprintf(prev_usb_status_, sizeof(prev_usb_status_), "%s", st.usb_status);
                tft_.setTextDatum(MC_DATUM);
                tft_.setTextColor(COL_MUTED, COL_HDR);
                tft_.setTextPadding(220);
                tft_.drawString(st.usb_status, WIDTH / 2, 156, 2);
                tft_.setTextPadding(0);
                tft_.setTextDatum(TL_DATUM);
            }
        }
#else
        (void)st;
        (void)net_badge;
        (void)show_ap_banner;
        (void)ap_ssid;
        (void)code;
#endif
    }

    void display() {
        // Direct TFT_eSPI rendering updates immediately; kept for interface parity.
    }

    TouchAction poll_touch_action(bool show_ap_banner, bool allow_write) {
#ifdef ARDUINO
        if (!touch_ready_) return TouchAction::NONE;

        int16_t tx = 0, ty = 0;
        const bool pressed = read_touch_point(tx, ty);
        const uint32_t now = millis();

        if (!pressed) {
            was_pressed_ = false;
            return TouchAction::NONE;
        }
        if (was_pressed_ && (now - last_touch_ms_) < 280) {
            return TouchAction::NONE;
        }
        was_pressed_   = true;
        last_touch_ms_ = now;

        if (show_ap_banner) {
            return TouchAction::DISMISS_AP;
        }
        if (!allow_write || ty < 188) {
            return TouchAction::NONE;
        }

        // Bottom touch bar regions (y=190..238):
        // [PRS: 4..68] [H-: 72..98] [H+: 126..152] [F-: 156..182] [F+: 210..236] [D-: 240..266] [D+: 292..318]
        if (tx >= 4 && tx <= 68)   return TouchAction::PRS;
        if (tx >= 72 && tx <= 102) return TouchAction::HEATER_DOWN;
        if (tx >= 122 && tx <= 152) return TouchAction::HEATER_UP;
        if (tx >= 156 && tx <= 186) return TouchAction::FAN_DOWN;
        if (tx >= 206 && tx <= 236) return TouchAction::FAN_UP;
        if (tx >= 240 && tx <= 270) return TouchAction::DRUM_DOWN;
        if (tx >= 288 && tx <= 318) return TouchAction::DRUM_UP;
#else
        (void)show_ap_banner;
        (void)allow_write;
#endif
        return TouchAction::NONE;
    }

private:
    enum class ScreenMode : uint8_t { NONE, SPLASH, DASHBOARD };

    static constexpr uint16_t COL_BG      = 0x0841; // Deep slate #080c14
    static constexpr uint16_t COL_HDR     = 0x10A3; // Header #10151c
    static constexpr uint16_t COL_CARD    = 0x18E4; // Card #181c24
    static constexpr uint16_t COL_BORDER  = 0x3186; // Subtle border
    static constexpr uint16_t COL_TEXT    = 0xFFFF; // White
    static constexpr uint16_t COL_MUTED   = 0x8410; // Slate gray
    static constexpr uint16_t COL_EMERALD = 0x168A; // Emerald green
    static constexpr uint16_t COL_AMBER   = 0xFD20; // Amber
    static constexpr uint16_t COL_ORANGE  = 0xFC60; // Orange
    static constexpr uint16_t COL_CYAN    = 0x07FF; // Cyan
    static constexpr uint16_t COL_RED     = 0xF800; // Red

    ScreenMode last_screen_       = ScreenMode::NONE;
    bool       prev_ap_banner_    = false;
    bool       prev_waiting_      = false;
    bool       prev_allow_write_  = false;
    char       prev_usb_status_[48] = {0};
    bool       touch_ready_       = false;
    bool       was_pressed_    = false;
    uint32_t   last_touch_ms_  = 0;

#ifdef ARDUINO
    TFT_eSPI tft_;

    static uint16_t parse_hex_color(const char* hex) {
        if (!hex || hex[0] != '#' || std::strlen(hex) < 7) return COL_EMERALD;
        uint32_t rgb = static_cast<uint32_t>(std::strtoul(hex + 1, nullptr, 16));
        uint8_t r = (rgb >> 16) & 0xFF;
        uint8_t g = (rgb >> 8) & 0xFF;
        uint8_t b = rgb & 0xFF;
        return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
    }

    void draw_static_chrome(bool allow_write) {
        tft_.fillRect(0, 0, WIDTH, 24, COL_HDR);
        tft_.drawFastHLine(0, 24, WIDTH, COL_BORDER);

        // Two telemetry cards
        tft_.fillRoundRect(4, 54, 154, 72, 6, COL_CARD);
        tft_.drawRoundRect(4, 54, 154, 72, 6, COL_BORDER);
        tft_.fillRoundRect(162, 54, 154, 72, 6, COL_CARD);
        tft_.drawRoundRect(162, 54, 154, 72, 6, COL_BORDER);

        // Chart frame
        tft_.fillRoundRect(4, 132, WIDTH - 8, 52, 4, COL_CARD);
        tft_.drawRoundRect(4, 132, WIDTH - 8, 52, 4, COL_BORDER);

        // Bottom control buttons
        const uint16_t btn_border = allow_write ? COL_EMERALD : COL_BORDER;
        tft_.fillRoundRect(4, 190, 64, 46, 6, COL_CARD);
        tft_.drawRoundRect(4, 190, 64, 46, 6, btn_border);
        tft_.setTextDatum(MC_DATUM);
        tft_.setTextColor(allow_write ? COL_TEXT : COL_MUTED, COL_CARD);
        tft_.drawString("PRS", 36, 213, 2);

        const int xs[3] = {72, 156, 240};
        const char* labels[3] = {"PWR", "FAN", "DRM"};
        for (int i = 0; i < 3; ++i) {
            int bx = xs[i];
            tft_.fillRoundRect(bx, 190, 78, 46, 6, COL_CARD);
            tft_.drawRoundRect(bx, 190, 78, 46, 6, btn_border);
            tft_.setTextColor(COL_MUTED, COL_CARD);
            tft_.drawString(labels[i], bx + 39, 198, 1);
            tft_.setTextColor(allow_write ? COL_CYAN : COL_MUTED, COL_CARD);
            tft_.drawString("-", bx + 12, 220, 4);
            tft_.drawString("+", bx + 66, 220, 4);
        }
        tft_.setTextDatum(TL_DATUM);
    }

    void draw_control_values(const BulletState& st) {
        tft_.setTextDatum(MC_DATUM);
        tft_.setTextColor(COL_TEXT, COL_CARD);
        tft_.setTextPadding(28);
        char buf[8];

        std::snprintf(buf, sizeof(buf), "%u", st.heater_power);
        tft_.drawString(buf, 72 + 39, 220, 2);

        std::snprintf(buf, sizeof(buf), "%u", st.fan_speed);
        tft_.drawString(buf, 156 + 39, 220, 2);

        std::snprintf(buf, sizeof(buf), "%u", st.drum_speed);
        tft_.drawString(buf, 240 + 39, 220, 2);

        tft_.setTextPadding(0);
        tft_.setTextDatum(TL_DATUM);
    }

    void draw_chart(const BulletState& st) {
        const int gx = 8;
        const int gy = 135;
        const int gw = WIDTH - 16;
        const int gh = 46;
        tft_.fillRect(gx, gy, gw, gh, COL_CARD);

        if (st.hist_count < 2) {
            tft_.setTextDatum(MC_DATUM);
            tft_.setTextColor(COL_MUTED, COL_CARD);
            tft_.drawString("COLLECTING CURVE...", WIDTH / 2, gy + gh / 2, 1);
            tft_.setTextDatum(TL_DATUM);
            return;
        }

        const size_t n = st.hist_count < static_cast<size_t>(gw) ? st.hist_count : static_cast<size_t>(gw);
        const float t_min = 60.0f;
        const float t_max = 260.0f;

        auto map_y = [&](float temp) -> int {
            float norm = (temp - t_min) / (t_max - t_min);
            if (norm < 0.0f) norm = 0.0f;
            if (norm > 1.0f) norm = 1.0f;
            return gy + gh - 1 - static_cast<int>(norm * (gh - 2));
        };

        int prev_x = gx;
        int prev_bt_y = 0, prev_ibts_y = 0;
        for (size_t i = 0; i < n; ++i) {
            size_t offset = st.hist_count - n + i;
            size_t idx = (st.hist_head + HISTORY_MAX_POINTS - st.hist_count + offset) % HISTORY_MAX_POINTS;
            int x = gx + static_cast<int>((i * (gw - 1)) / (n - 1));
            int bt_y   = map_y(st.hist_bt[idx]);
            int ibts_y = map_y(st.hist_ibts[idx]);
            if (i > 0) {
                tft_.drawLine(prev_x, prev_ibts_y, x, ibts_y, COL_CYAN);
                tft_.drawLine(prev_x, prev_bt_y, x, bt_y, COL_ORANGE);
            }
            prev_x      = x;
            prev_bt_y   = bt_y;
            prev_ibts_y = ibts_y;
        }
    }

    bool read_touch_point(int16_t& x, int16_t& y) {
        Wire1.beginTransmission(fnk0104b::I2C_ADDR_TOUCH);
        Wire1.write(0x02);
        if (Wire1.endTransmission(false) != 0) return false;
        if (Wire1.requestFrom(fnk0104b::I2C_ADDR_TOUCH, static_cast<uint8_t>(5)) != 5) return false;

        uint8_t buf[5];
        for (int i = 0; i < 5; ++i) buf[i] = Wire1.read();
        const uint8_t touches = buf[0] & 0x0F;
        if (touches == 0 || touches > 2) return false;

        const int16_t raw_x = ((buf[1] & 0x0F) << 8) | buf[2];
        const int16_t raw_y = ((buf[3] & 0x0F) << 8) | buf[4];

        // Map portrait 240x320 to landscape 320x240 (setRotation(1))
        x = raw_y;
        y = 240 - 1 - raw_x;
        if (x < 0) x = 0;
        if (x >= WIDTH) x = WIDTH - 1;
        if (y < 0) y = 0;
        if (y >= HEIGHT) y = HEIGHT - 1;
        return true;
    }
#endif
};

} // namespace bulletspy
