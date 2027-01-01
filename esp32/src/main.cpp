/**
 * @file main.cpp
 * @brief BulletSpy S3 Firmware for the Waveshare ESP32-S3-RLCD-4.2
 *
 * SPDX-License-Identifier: PolyForm-Shield-1.0.0
 * Copyright (c) 2026 Beanzilla Coffee Worldwide LLC. All rights reserved.
 * Required Notice: Copyright (c) 2026 Beanzilla Coffee Worldwide LLC. All rights reserved. Beanzilla, Beanzilla Coffee Worldwide, the Beanzilla Kaiju logo, and BulletSpy are trademarks of Beanzilla Coffee Worldwide LLC.
 *
 * Features:
 *  - 4Hz (250ms) Aillio Bullet R2 & R1/IBTS USB OTG Host Poller + Binary Unpacker
 *  - Automatic Simulated Binary Frame Mode when unplugged from roaster
 *  - Real-time 400x300 Sitronix ST7305 Paper-Like RLCD Dashboard (2x4 block GRAM)
 *  - Onboard SHTC3 Ambient Temp/Humidity + 18650 Battery % + ES8311 I2S Audio Chimes
 *  - Zero-Cable Wi-Fi Setup: MicroSD /config.json + SoftAP Captive Portal + NVS Flash
 *  - Embedded Gzipped Dark-Mode Web Dashboard (11.8 KB PROGMEM) + /ws WebSocket Stream
 *  - Automatic MicroSD Roast Batch CSV Logging (/roasts/latest_roast.csv)
 */

#include <Arduino.h>
#include <ArduinoJson.h>
#include <AsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <soc/usb_serial_jtag_struct.h>

#include "access_code.h"
#include "audio_alerts.h"
#include "bullet_protocol.h"
#include "dashboard_html.h"
#include "ota_updater.h"
#ifdef BOARD_FNK0104B
#include "pins_fnk0104b.h"
#include "tft_display.h"
#else
#include "pins_rlcd42.h"
#include "st7305_rlcd.h"
#endif
#include "usb_bullet_host.h"
#include "wifi_provision.h"

using namespace bulletspy;

#ifdef BOARD_BEANZILLA
#include <SPI.h>
#include "max31856.h"
#include "pins_beanzilla.h"
struct TcBus {
    SPIClass& spi;
    int cs;
    void transfer(uint8_t* b, size_t n) {
        spi.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE1));
        digitalWrite(cs, LOW);
        spi.transfer(b, n);
        digitalWrite(cs, HIGH);
        spi.endTransaction();
    }
};
static SPIClass g_tc_spi(FSPI);   // the TFT uses HSPI
static TcBus g_bus1{g_tc_spi, beanzilla::PIN_TC_CS1}, g_bus2{g_tc_spi, beanzilla::PIN_TC_CS2};
static Max31856<TcBus> g_tc1(g_bus1), g_tc2(g_bus2);
#endif

// Allocate a 32 KB stack for loopTask so WiFiClientSecure (mbedtls TLS 1.2/1.3 + ECDSA P-256)
// never overflows the default 8 KB Arduino loopTask stack during GitHub Release OTA checks.
SET_LOOP_TASK_STACK_SIZE(32 * 1024);

#ifdef BOARD_FNK0104B
static TftDisplay       g_display;
#else
static ST7305Display    g_display;
#endif
static BoardPeripherals g_peripherals;
static ProvisionManager g_provision;
static BulletUsbHost    g_bullet;
static OtaManager       g_ota;
static AccessGuard      g_access;

static AsyncWebServer   g_server(80);
static AsyncWebSocket   g_ws("/ws");

// BeanzillaBoard has a dedicated roaster port, so it needs no flash window at boot.
#ifdef BOARD_BEANZILLA
static constexpr uint32_t USB_HOST_DELAY_MS = 0;
#else
static constexpr uint32_t USB_HOST_DELAY_MS = 10000;
#endif

static uint32_t g_last_poll_ms         = 0;
static uint32_t g_last_sensor_ms       = 0;
static uint32_t g_last_sd_log_ms       = 0;
static bool     g_last_key_state       = HIGH;
static bool     g_pc_usb_host_detected = false;
static String   g_usb_mode_pref        = "AUTO";

static void apply_usb_mode_pref(const String& pref) {
    if (pref == "FORCE_HOST") {
        g_usb_mode_pref = "FORCE_HOST";
        g_bullet.set_usb_mode_pref("FORCE_HOST");
        g_bullet.force_start_usb_host_tasks();
    } else if (pref == "SIMULATED") {
        g_usb_mode_pref = "SIMULATED";
        g_bullet.set_usb_mode_pref("SIMULATED");
    } else {
        g_usb_mode_pref = "AUTO";
        g_bullet.set_usb_mode_pref("AUTO");
    }
}

static void check_pc_usb_host_latch() {
    if (USB_SERIAL_JTAG.int_raw.sof_int_raw ||
        USB_SERIAL_JTAG.fram_num.sof_frame_index != 0
#if ARDUINO_USB_CDC_ON_BOOT
        || HWCDC::isPlugged()
#endif
    ) {
        g_pc_usb_host_detected = true;
    }
}

static void send_gzipped_dashboard(AsyncWebServerRequest* req) {
    AsyncWebServerResponse* res = req->beginResponse(
        200, "text/html; charset=utf-8", DASHBOARD_HTML_GZ, DASHBOARD_HTML_GZ_LEN
    );
    res->addHeader("Content-Encoding", "gzip");
    res->addHeader("Cache-Control", "no-cache");
    req->send(res);
}

static AccessResult check_code(AsyncWebServerRequest* req) {
    String given;
    if (req->hasHeader("X-BulletSpy-Code"))  given = req->header("X-BulletSpy-Code");
    else if (req->hasParam("code", true))    given = req->getParam("code", true)->value();
    return g_access.check(given.c_str(), millis());
}

// Everything that changes something must pass this: it needs the code from the screen.
// Sends the refusal itself and returns false when the code is not right.
static bool allow_or_refuse(AsyncWebServerRequest* req, AccessResult result) {
    switch (result) {
        case AccessResult::OK:
            return true;
        case AccessResult::LOCKED:
            req->send(429, "application/json",
                      "{\"ok\":false,\"detail\":\"Too many wrong codes. Wait 15 seconds and try again.\"}");
            return false;
        case AccessResult::WRONG:
            req->send(401, "application/json",
                      "{\"ok\":false,\"detail\":\"Wrong code. Use the 8 digits on the BulletSpy screen.\"}");
            return false;
        default:
            req->send(401, "application/json",
                      "{\"ok\":false,\"detail\":\"Enter the 8-digit code from the BulletSpy screen.\"}");
            return false;
    }
}

// The WebSocket only sends telemetry. Commands go through /api/command, which checks the code.
static void on_ws_event(AsyncWebSocket* /*server*/, AsyncWebSocketClient* client,
                        AwsEventType type, void* /*arg*/, uint8_t* /*data*/, size_t /*len*/) {
    if (type == WS_EVT_CONNECT) {
        std::string snap = state_to_json(g_bullet.snapshot());
        client->text(snap.c_str(), snap.size());
    }
}

static volatile uint32_t g_pending_restart_ms = 0;
static volatile bool     g_pending_gh_check   = false;
static volatile bool     g_pending_gh_ota     = false;
static String            g_gh_check_cache     = "";

static void setup_http_routes() {
    g_ws.onEvent(on_ws_event);
    g_server.addHandler(&g_ws);

    // Register specific routes FIRST so ESPAsyncWebServer prefix-matching on "/" never shadows them
    g_server.on("/setup", HTTP_GET, [](AsyncWebServerRequest* req) {
        req->send(200, "text/html; charset=utf-8", CAPTIVE_PORTAL_HTML);
    });

    g_server.on("/dashboard", HTTP_GET, [](AsyncWebServerRequest* req) {
        send_gzipped_dashboard(req);
    });

    g_server.on("/api/scan", HTTP_GET, [](AsyncWebServerRequest* req) {
        bool refresh = req->hasParam("refresh");
        String scan_json = g_provision.get_scan_json(refresh);
        req->send(200, "application/json", scan_json);
    });

    // Non-blocking GitHub Release OTA check endpoint
    g_server.on("/api/ota/check", HTTP_GET, [](AsyncWebServerRequest* req) {
        if (req->hasParam("refresh") || g_gh_check_cache.length() == 0) {
            g_pending_gh_check = true;
            req->send(200, "application/json", "{\"checking\":true}");
            return;
        }
        req->send(200, "application/json", g_gh_check_cache);
    });

    // Trigger GitHub Release HTTPS download + SHA-256/ECDSA verified flash
    g_server.on("/api/ota/github", HTTP_POST, [](AsyncWebServerRequest* req) {
        if (!allow_or_refuse(req, check_code(req))) return;
        g_pending_gh_ota = true;
        req->send(200, "application/json",
                  "{\"ok\":true,\"detail\":\"Downloading & verifying GitHub Release on ESP32-S3 (watch RLCD screen)...\"}");
    });

    // Browser Multipart .bin Firmware Upload (/api/ota/upload)
    g_server.on(
        "/api/ota/upload", HTTP_POST,
        [](AsyncWebServerRequest* req) {
            AccessResult access = req->_tempObject ? *static_cast<AccessResult*>(req->_tempObject)
                                                   : check_code(req);
            if (!allow_or_refuse(req, access)) return;
            if (!req->_tempObject) {
                req->send(400, "application/json", "{\"ok\":false,\"detail\":\"No firmware file received\"}");
                return;
            }
            JsonDocument res;
            res["ok"]     = g_ota.browser_upload_ok();
            res["sha256"] = g_ota.last_sha256_hex();
            res["detail"] = g_ota.browser_upload_ok() ? "Firmware verified and flashed" : g_ota.browser_upload_error();
            String out;
            serializeJson(res, out);
            req->send(g_ota.browser_upload_ok() ? 200 : 400, "application/json", out);
            if (g_ota.browser_upload_ok()) {
                g_pending_restart_ms = millis() + 900;
            }
        },
        [](AsyncWebServerRequest* req, const String& /*filename*/, size_t index, uint8_t* data, size_t len, bool final) {
            // Check the code once per request, before the first byte reaches flash.
            if (!req->_tempObject) {
                req->_tempObject = malloc(sizeof(AccessResult));   // the request frees it
                if (!req->_tempObject) return;
                *static_cast<AccessResult*>(req->_tempObject) = check_code(req);
            }
            if (*static_cast<AccessResult*>(req->_tempObject) != AccessResult::OK) return;
            if (index == 0) {
                g_ota.begin_browser_upload();
            }
            if (len > 0) {
                g_ota.write_browser_chunk(data, len, index);
            }
            if (final) {
                String exp_sha = req->hasParam("sha256", false) ? req->getParam("sha256", false)->value() : "";
                g_ota.finish_browser_upload(exp_sha);
            }
        }
    );

    g_server.on("/api/state", HTTP_GET, [](AsyncWebServerRequest* req) {
        std::string json = state_to_json(g_bullet.snapshot());
        req->send(200, "application/json", json.c_str());
    });

    // Lets the dashboard check a code before saving it in the browser
    g_server.on("/api/unlock", HTTP_POST, [](AsyncWebServerRequest* req) {
        if (!allow_or_refuse(req, check_code(req))) return;
        req->send(200, "application/json", "{\"ok\":true}");
    });

    // Turns roaster control on (enable=1) or off (enable=0), without a reboot
    g_server.on("/api/control", HTTP_POST, [](AsyncWebServerRequest* req) {
        if (!allow_or_refuse(req, check_code(req))) return;
        if (!req->hasParam("enable", true)) {
            req->send(400, "application/json", "{\"ok\":false,\"detail\":\"Missing enable\"}");
            return;
        }
        bool enable = req->getParam("enable", true)->value() == "1";
        g_provision.save_allow_write(enable);
        g_bullet.set_allow_write(enable);
        req->send(200, "application/json", "{\"ok\":true}");
    });

    // Wi-Fi & device configuration handler
    g_server.on("/api/wifi", HTTP_POST, [](AsyncWebServerRequest* req) {
        if (!allow_or_refuse(req, check_code(req))) return;
        auto get_p = [req](const char* name, const char* def_val) -> String {
            if (req->hasParam(name, false)) return req->getParam(name, false)->value();
            if (req->hasParam(name, true))  return req->getParam(name, true)->value();
            return String(def_val);
        };
        String ssid = get_p("ssid", "");
        String pass = get_p("password", "");
        String host = get_p("hostname", "bulletspy");
        bool allow_w = req->hasParam("allow_write", false) || req->hasParam("allow_write", true);
        float drop_c = get_p("target_drop_c", "210").toFloat();
        if (drop_c < 150.0f || drop_c > 250.0f) drop_c = 210.0f;

        g_provision.save_nvs(ssid.c_str(), pass.c_str(), host.c_str(), allow_w, drop_c);
        g_bullet.set_allow_write(allow_w);
        g_bullet.set_target_drop(drop_c);

        req->send(200, "text/html; charset=utf-8",
                  "<html><body style='background:#090d16;color:#10b981;font-family:sans-serif;padding:32px'>"
                  "<h2>Saved! Rebooting BulletSpy S3 and joining 2.4 GHz Wi-Fi...</h2>"
                  "<p>Connecting to <b>" + String(g_provision.config().wifi_ssid) + "</b>...</p>"
                  "<p>Check the 4.2&quot; RLCD screen top-right badge for the assigned IP address, or open "
                  "<b>http://" + String(g_provision.config().hostname) + ".local</b> in ~15 seconds.</p></body></html>");
        g_pending_restart_ms = millis() + 800;
    });

    // JSON command POST endpoint (/api/command)
    g_server.on(
        "/api/command", HTTP_POST,
        [](AsyncWebServerRequest* /*req*/) {},
        nullptr,
        [](AsyncWebServerRequest* req, uint8_t* data, size_t len, size_t index, size_t /*total*/) {
            if (index != 0) return;
            if (!allow_or_refuse(req, check_code(req))) return;
            JsonDocument doc;
            if (deserializeJson(doc, data, len) != DeserializationError::Ok) {
                req->send(400, "application/json", "{\"ok\":false,\"detail\":\"Invalid JSON\"}");
                return;
            }
            const char* action = doc["action"] | "";
            if (std::strcmp(action, "usb_mode") == 0) {
                const char* mode_val = doc["value"] | "AUTO";
                apply_usb_mode_pref(String(mode_val));
                JsonDocument res;
                res["ok"]     = true;
                res["action"] = "usb_mode";
                res["value"]  = g_usb_mode_pref;
                String out;
                serializeJson(res, out);
                req->send(200, "application/json", out);
                return;
            }
            bool has_val = !doc["value"].isNull();
            int val = doc["value"] | 0;

            std::vector<std::string> pkts;
            if (!g_bullet.dispatch_command(action, val, has_val, pkts)) {
                req->send(403, "application/json",
                          "{\"ok\":false,\"detail\":\"Write mode disabled or invalid command\"}");
                return;
            }

            JsonDocument res;
            res["ok"]     = true;
            res["action"] = action;
            if (has_val) res["value"] = val;
            JsonArray arr = res["queued_packets_hex"].to<JsonArray>();
            for (const auto& h : pkts) arr.add(h);

            String out;
            serializeJson(res, out);
            req->send(200, "application/json", out);
        }
    );

    // Root route registered after specific routes
    g_server.on("/", HTTP_GET, [](AsyncWebServerRequest* req) {
        if (g_provision.is_ap_setup_mode()) {
            req->send(200, "text/html; charset=utf-8", CAPTIVE_PORTAL_HTML);
        } else {
            send_gzipped_dashboard(req);
        }
    });

    // Captive portal catch-all: serve setup HTML directly with 200 OK (no 302 redirect loops!)
    g_server.onNotFound([](AsyncWebServerRequest* req) {
        if (g_provision.is_ap_setup_mode()) {
            req->send(200, "text/html; charset=utf-8", CAPTIVE_PORTAL_HTML);
        } else {
            req->send(404, "text/plain", "Not Found");
        }
    });

    g_server.begin();
}

void setup() {
    Serial.begin(115200);
    check_pc_usb_host_latch();

    // 1. Initialize onboard I2C, SHTC3, ES8311 DAC, and side buttons
    g_peripherals.begin();

#ifdef BOARD_BEANZILLA
    for (int cs : {beanzilla::PIN_TC_CS1, beanzilla::PIN_TC_CS2}) {
        pinMode(cs, OUTPUT);
        digitalWrite(cs, HIGH);
    }
    g_tc_spi.begin(beanzilla::PIN_TC_SCK, beanzilla::PIN_TC_MISO, beanzilla::PIN_TC_MOSI);
    g_tc1.begin();
    g_tc2.begin();
#endif

    // Escape hatch: Hold the user/boot button at power-on to keep USB Serial debug mode
#ifdef BOARD_FNK0104B
    bool hold_key_at_boot = (digitalRead(fnk0104b::PIN_BTN_BOOT) == LOW);
#else
    bool hold_key_at_boot = (digitalRead(rlcd42::PIN_BTN_KEY) == LOW);
#endif
    if (hold_key_at_boot) {
        delay(300);
        Serial.println("[BulletSpy S3] KEY held at boot -> USB Host skipped (Serial Debug Active)");
    }

    // 2. Initialize the 4.2" 400x300 ST7305 Reflective LCD & show Beanzilla Boot Splash
    g_display.begin();
    g_display.render_boot_splash("SCANNING 2.4GHZ & CONNECTING WIFI...");
    g_display.display();
    delay(800);
    check_pc_usb_host_latch();

    // 3. Mount MicroSD (/config.json), load NVS flash, and join Wi-Fi or start SoftAP Captive Portal
    g_provision.begin();
    check_pc_usb_host_latch();

    // 3b. Check for /update.bin on MicroSD card (auto-verifies ESP32-S3 header + SHA-256 and flashes)
    if (g_ota.check_and_apply_sdcard_update(g_provision.is_sd_mounted(), g_display)) {
        g_peripherals.play_tone(1046, 120);
        g_peripherals.play_tone(1318, 180);
        ESP.restart();
    }

    // 4. Start the Aillio Bullet R2/R1 USB OTG Host task (or Simulated mode)
    const auto& cfg = g_provision.config();
    g_bullet.begin(cfg.allow_write, hold_key_at_boot);
    g_bullet.set_target_drop(cfg.target_drop_c);

    g_access.begin(g_provision.access_code());

    // 5. Start Async HTTP + WebSocket Server
    setup_http_routes();

    // Play startup ready chime on ES8311 speaker
    g_peripherals.play_tone(880, 90);
}

void loop() {
    check_pc_usb_host_latch();
    g_provision.loop();
    g_ws.cleanupClients();

    const uint32_t now_ms = millis();

    if (g_pending_restart_ms != 0 && (int32_t)(now_ms - g_pending_restart_ms) >= 0) {
        ESP.restart();
    }

    if (g_pending_gh_check) {
        g_pending_gh_check = false;
        g_gh_check_cache   = g_ota.check_github_release_json();
    }

    if (g_pending_gh_ota) {
        g_pending_gh_ota = false;
        g_display.render_boot_splash("DOWNLOADING & VERIFYING GITHUB OTA...");
        g_display.display();
        String msg;
        if (g_ota.pull_and_flash_from_github(msg)) {
            g_display.render_boot_splash("OTA VERIFIED & COMPLETE! REBOOTING...");
            g_display.display();
            g_peripherals.play_tone(1046, 120);
            g_peripherals.play_tone(1318, 180);
            delay(800);
            ESP.restart();
        } else {
            Serial.printf("[BulletSpy GitHub-OTA] Failed: %s\n", msg.c_str());
        }
    }

    if (g_usb_mode_pref == "FORCE_HOST") {
        g_bullet.force_start_usb_host_tasks();
    } else if (g_usb_mode_pref == "AUTO") {
        // Keep a 10s flash window at boot, then start USB Host (even in AP setup mode).
        // Hold KEY (RLCD42) or BOOT (FNK0104B) at power-on to keep USB Serial debug mode.
        if (now_ms > USB_HOST_DELAY_MS) {
            g_bullet.start_usb_host_tasks();
        } else if (!g_bullet.usb_tasks_started()) {
            g_bullet.set_usb_status("BOOT_WAIT_10S");
        }
    }

    // Hardware button & touchscreen input
#ifdef BOARD_FNK0104B
    bool key_state = digitalRead(fnk0104b::PIN_BTN_BOOT);
    if (key_state == LOW && g_last_key_state == HIGH) {
        if (g_provision.show_ap_banner()) {
            g_provision.dismiss_ap_banner();
        } else {
            std::vector<std::string> pkts;
            g_bullet.dispatch_command("prs", 0, false, pkts);
        }
    }
    g_last_key_state = key_state;

    TouchAction ta = g_display.poll_touch_action(g_provision.show_ap_banner(), g_bullet.snapshot().allow_write);
    if (ta != TouchAction::NONE) {
        std::vector<std::string> pkts;
        switch (ta) {
            case TouchAction::DISMISS_AP:  g_provision.dismiss_ap_banner(); break;
            case TouchAction::PRS:         g_bullet.dispatch_command("prs", 0, false, pkts); break;
            case TouchAction::HEATER_UP:   g_bullet.dispatch_command("heater_up", 0, false, pkts); break;
            case TouchAction::HEATER_DOWN: g_bullet.dispatch_command("heater_down", 0, false, pkts); break;
            case TouchAction::FAN_UP:      g_bullet.dispatch_command("fan_up", 0, false, pkts); break;
            case TouchAction::FAN_DOWN:    g_bullet.dispatch_command("fan_down", 0, false, pkts); break;
            case TouchAction::DRUM_UP:     g_bullet.dispatch_command("drum_up", 0, false, pkts); break;
            case TouchAction::DRUM_DOWN:   g_bullet.dispatch_command("drum_down", 0, false, pkts); break;
            default: break;
        }
    }
#else
    // Side [KEY] button (GPIO18): dismisses AP setup banner on RLCD or advances PRS cycle
    bool key_state = digitalRead(rlcd42::PIN_BTN_KEY);
    if (key_state == LOW && g_last_key_state == HIGH) {
        if (g_provision.show_ap_banner()) {
            g_provision.dismiss_ap_banner();
        } else {
            std::vector<std::string> pkts;
            if (g_bullet.dispatch_command("prs", 0, false, pkts)) {
                g_peripherals.play_tone(1046, 60);
            }
        }
    }
    g_last_key_state = key_state;
#endif

    // Poll onboard SHTC3 ambient sensor + 18650 battery voltage every 2 seconds
    if ((now_ms - g_last_sensor_ms) >= 2000) {
        g_last_sensor_ms = now_ms;
        float room_t = 24.0f, room_rh = 45.0f, bat_v = 4.10f;
        uint8_t bat_pct = 95;
        g_peripherals.poll_sensors(room_t, room_rh, bat_v, bat_pct);
        g_bullet.update_board_metrics(room_t, room_rh, bat_v, bat_pct);
        if (g_provision.is_ap_setup_mode()) {
            Serial.printf("[BulletSpy AP Diag] %s\n", g_provision.get_scan_json(false).c_str());
        }
    }

    // Main 4Hz (250ms) USB Telemetry Poll + RLCD Render + WebSocket Broadcast
    if ((now_ms - g_last_poll_ms) >= 250) {
        g_last_poll_ms = now_ms;
        double now_sec = now_ms / 1000.0;

        g_bullet.poll_step(now_sec);
#ifdef BOARD_BEANZILLA
        g_bullet.update_probes(g_tc1.read_c(), g_tc2.read_c());
#endif
        BulletState snap = g_bullet.snapshot();

        // Check audio alarms (Charge Ready, First Crack, Approaching Target, Drop Now)
        g_peripherals.check_roast_alarms(snap);

        // Render and push frame to the display
        g_display.render_dashboard(snap, g_provision.status_label(), g_provision.show_ap_banner(),
                                   g_provision.ap_ssid(), g_provision.access_code_label());
        g_display.display();

        // Broadcast 4Hz JSON snapshot to any connected browser WebSockets
        if (g_ws.count() > 0) {
            std::string payload = state_to_json(snap);
            g_ws.textAll(payload.c_str(), payload.size());
        }

        // Log 1Hz CSV row to MicroSD card during active roasting
        if ((now_ms - g_last_sd_log_ms) >= 1000) {
            g_last_sd_log_ms = now_ms;
            g_provision.log_roast_sample_to_sd(snap);
        }
    }

    delay(5);
}
