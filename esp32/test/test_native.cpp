/**
 * @file test_native.cpp
 * @brief Host-runnable C++17 unit test suite verifying:
 *
 * SPDX-License-Identifier: PolyForm-Shield-1.0.0
 * Copyright (c) 2026 Beanzilla Coffee Worldwide LLC. All rights reserved.
 * Required Notice: Copyright (c) 2026 Beanzilla Coffee Worldwide LLC. All rights reserved. Beanzilla, Beanzilla Coffee Worldwide, the Beanzilla Kaiju logo, and BulletSpy are trademarks of Beanzilla Coffee Worldwide LLC.
 *
 *  1. AillioLib VID/PID resolution, R1/R2 session mapping into BulletState
 *  2. Simulated telemetry synthesis & read-only command guard
 *  3. Roast stage classification & curve-aware ETA countdown
 *  4. TftDisplay & ST7305Display host-side rendering
 *  5. ESP32-S3 OTA image header security guard
 */

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "../include/access_code.h"
#include "../include/bullet_protocol.h"
#include "../include/ota_updater.h"
#include "../include/st7305_rlcd.h"
#include "../include/tft_display.h"

using namespace bulletspy;

static int mock_write(void*, const uint8_t*, size_t, uint32_t) { return 0; }
static int mock_read(void*, uint8_t*, size_t, uint32_t) { return -1; }
static void mock_delay(void*, uint32_t) {}
static uint32_t mock_now(void*) { return 1000; }

static void test_ailliolib_integration() {
    assert(aillio_model_from_vid_pid(AILLIO_USB_VID, AILLIO_USB_PID_R2) == AILLIO_MODEL_R2);
    assert(aillio_model_from_vid_pid(AILLIO_USB_VID, AILLIO_USB_PID_R1_REV3) == AILLIO_MODEL_R1_REV3);
    assert(aillio_model_from_vid_pid(AILLIO_USB_VID, AILLIO_USB_PID_R1) == AILLIO_MODEL_R1);
    assert(aillio_model_from_vid_pid(0x1234, 0x5678) == AILLIO_MODEL_UNKNOWN);

    aillio_t r{};
    aillio_transport_t t = {nullptr, mock_write, mock_read, mock_delay, mock_now};
    assert(aillio_init(&r, &t, AILLIO_MODEL_R2) == AILLIO_OK);
    assert(aillio_arm(&r, AILLIO_ARM_READ) == AILLIO_OK);

    // Populate R2 decoded frames in session and map via apply_aillio_session
    r.r2_a0.ibts_bt_c = 218.4f;
    r.r2_a0.ibts_bt_ror = 9.2f;
    r.r2_a0.probe_c = 201.5f;
    r.r2_a0.probe_ror = 8.5f;
    r.r2_a0.exhaust_air_c_x10 = 1550;
    r.r2_a0.roast_min = 7;
    r.r2_a0.roast_sec = 42;
    r.r2_a0.heater = 6;
    r.r2_a0.fan = 5;
    r.r2_a0.drum = 9;
    r.r2_a0.state = AILLIO_STATE_ROASTING;
    r.r2_a0_valid = true;

    r.snap.model = AILLIO_MODEL_R2;
    r.snap.bt_c = 218.4f;
    r.snap.bt_ror = 9.2f;
    r.snap.probe_c = 201.5f;
    r.snap.probe_ror = 8.5f;
    r.snap.heater = 6;
    r.snap.fan = 5;
    r.snap.drum = 9;
    r.snap.roast_min = 7;
    r.snap.roast_sec = 42;
    r.snap.state = AILLIO_STATE_ROASTING;
    r.snap.valid = true;

    BulletState st;
    apply_aillio_session(r, st);
    assert(st.protocol == 2);
    assert(std::fabs(st.bean_temp_c - 201.5f) < 0.1f);
    assert(std::fabs(st.drum_temp_ibts_c - 218.4f) < 0.1f);
    assert(std::strcmp(st.roast_stage_short, "FIRST CRACK") == 0);
    assert(std::strcmp(st.roast_clock, "07:42") == 0);
    assert(st.heater_power == 6 && st.fan_speed == 5 && st.drum_speed == 9);
    std::printf("[PASS] test_ailliolib_integration (Stage=%s, Clock=%s)\n",
                st.roast_stage_short, st.roast_clock);
}

static void test_simulated_state_and_guard() {
    BulletState st;
    st.allow_write  = false;
    st.heater_power = 4;

    assert(!apply_simulated_command("heater", 8, true, st));
    assert(st.heater_power == 4);

    st.allow_write = true;
    assert(apply_simulated_command("heater", 8, true, st));
    assert(st.heater_power == 8);

    update_simulated_state(125.0, st);
    assert(st.minutes == 2 && st.seconds == 5);
    assert(std::strcmp(st.roast_clock, "02:05") == 0);
    assert(st.bean_temp_c > 130.0f && st.bean_temp_c < 235.0f);
    std::printf("[PASS] test_simulated_state_and_guard (BT=%.1fC, Clock=%s)\n",
                st.bean_temp_c, st.roast_clock);
}

static void test_displays() {
    ST7305Display rlcd;
    rlcd.render_boot_splash("INITIALIZING...");
    size_t splash_black_bytes = 0;
    for (size_t i = 0; i < ST7305Display::BUFFER_LEN; ++i) {
        if (rlcd.buffer()[i] != 0xFF) splash_black_bytes++;
    }
    assert(splash_black_bytes > 1000);

    BulletState st;
    st.cycle_id = AILLIO_STATE_ROASTING;
    st.minutes = 6;
    st.seconds = 42;
    st.bean_temp_c = 204.2f;
    st.drum_temp_ibts_c = 221.0f;
    st.bean_ror_c_min = 9.4f;
    st.heater_power = 8;
    st.fan_speed = 5;
    st.drum_speed = 9;
    for (int i = 0; i < 60; ++i) {
        float bt = 140.0f + i * 1.1f;
        st.push_history(bt, bt + 18.0f, 11.5f - i * 0.04f);
    }
    update_eta_to_drop(st);
    assert(st.eta_drop_seconds > 20 && st.eta_drop_seconds < 90);
    assert(st.eta_drop_str[0] == '-');

    TftDisplay tft;
    tft.begin();
    tft.render_boot_splash("BOOTING...");
    tft.render_dashboard(st, "192.168.1.42", false);
    assert(tft.poll_touch_action(false, true) == TouchAction::NONE);

    std::printf("[PASS] test_displays (ETA=%s [%ds], RLCD=%zu B, TFT 320x240 OK)\n",
                st.eta_drop_str, st.eta_drop_seconds, splash_black_bytes);
}

static void test_ota_security_header_guard() {
    char err[128] = {0};
    uint8_t valid_hdr[24] = {0};
    valid_hdr[0]  = 0xE9;
    valid_hdr[12] = 0x09;
    valid_hdr[13] = 0x00;
    assert(validate_esp32s3_image_header(valid_hdr, sizeof(valid_hdr), err, sizeof(err)) == true);

    uint8_t bad_magic[24] = {'<', 'h', 't', 'm', 'l', '>'};
    assert(validate_esp32s3_image_header(bad_magic, sizeof(bad_magic), err, sizeof(err)) == false);

    uint8_t wrong_chip[24] = {0};
    wrong_chip[0]  = 0xE9;
    wrong_chip[12] = 0x05;
    wrong_chip[13] = 0x00;
    assert(validate_esp32s3_image_header(wrong_chip, sizeof(wrong_chip), err, sizeof(err)) == false);

    std::printf("[PASS] test_ota_security_header_guard (ESP32-S3 0xE9/0x0009 enforced)\n");
}

static void test_probe_json() {
    BulletState st;
    std::string j = state_to_json(st);
    assert(j.find("\"probe_bt_c\":null") != std::string::npos);
    st.probe_bt_c = 201.25f;
    st.probe_et_c = 188.0f;
    j = state_to_json(st);
    assert(j.find("\"probe_bt_c\":201.2") != std::string::npos);
    assert(j.find("\"probe_et_c\":188.0") != std::string::npos);
    assert(j.back() == '}');
}

static void test_access_code() {
    AccessGuard g;
    assert(g.check("12345678", 0) == AccessResult::WRONG);      // no code set: nothing gets in
    assert(!g.begin("1234567") && !g.begin("1234567a") && !g.begin(nullptr));

    g = AccessGuard();
    assert(g.begin("04271983"));
    assert(g.check("04271983", 0) == AccessResult::OK);
    assert(g.check("0427 1983", 0) == AccessResult::OK);
    for (int i = 0; i < 50; ++i) assert(g.check("", 0) == AccessResult::MISSING);   // costs no tries

    const char* bad[] = {"04271984", "0427198", "042719830", "x", "    "};
    for (const char* b : bad) assert(g.check(b, 1000) == AccessResult::WRONG);
    assert(g.check("04271983", 1000) == AccessResult::LOCKED);  // even the right code has to wait
    assert(g.check("04271983", 12999) == AccessResult::LOCKED);
    assert(g.check("04271983", 13000) == AccessResult::OK);
    assert(g.check("00000000", 13000) == AccessResult::WRONG);  // success did not reset the limit
    assert(g.check("00000000", 13000) == AccessResult::LOCKED);

    // One hour of non-stop guessing, across the millis() rollover
    g = AccessGuard();
    g.begin("04271983");
    int guesses = 0;
    for (uint32_t t = 0; t < 3600000; t += 10) {
        if (g.check("00000000", 0xFFFFFFFFu - 1800000u + t) == AccessResult::WRONG) guesses++;
    }
    assert(guesses >= 300 && guesses <= 305);

    char label[10];
    format_access_code("04271983", label, sizeof(label));
    assert(std::strcmp(label, "0427 1983") == 0);

    BulletState st;
    assert(!st.allow_write);
    std::string j = state_to_json(st);
    assert(j.find("\"code_required\":true") != std::string::npos);
    std::printf("[PASS] test_access_code (%d guesses per hour)\n", guesses);
}

int main() {
    test_access_code();
    test_probe_json();
    test_ailliolib_integration();
    test_simulated_state_and_guard();
    test_displays();
    test_ota_security_header_guard();
    std::printf("\nAll C++17 ESP32-S3 BulletSpy tests passed!\n");
    return 0;
}
