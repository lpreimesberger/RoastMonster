#pragma once
/**
 * @file usb_bullet_host.h
 * @brief Native ESP32-S3 USB OTG Host Driver for Aillio Bullet R2 & R1/IBTS,
 *        backed by AillioLib (MIT) for all wire protocol framing & control.
 *
 * SPDX-License-Identifier: PolyForm-Shield-1.0.0
 * Copyright (c) 2026 Beanzilla Coffee Worldwide LLC. All rights reserved.
 * Required Notice: Copyright (c) 2026 Beanzilla Coffee Worldwide LLC. All rights reserved. Beanzilla, Beanzilla Coffee Worldwide, the Beanzilla Kaiju logo, and BulletSpy are trademarks of Beanzilla Coffee Worldwide LLC.
 */

#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "aillio/aillio.h"
#include "bullet_protocol.h"

#ifdef ARDUINO
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <usb/usb_host.h>

extern TaskHandle_t g_usb_daemon_task;   // usb_short_reset.cpp
#endif

namespace bulletspy {

class BulletUsbHost {
public:
    void begin(bool allow_write = false, bool skip_usb_host = false) {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.allow_write = allow_write;
        usb_host_enabled_  = !skip_usb_host;
#ifdef ARDUINO
        t0_ms_ = millis();
#endif
    }

    /**
     * @brief Starts the ESP-IDF USB Host tasks on Core 1 (APP_CPU) so Core 0
     *        (Wi-Fi + AsyncWebServer) is never starved.
     */
    void start_usb_host_tasks() {
#ifdef ARDUINO
        if (!usb_host_enabled_ || usb_tasks_started_) {
            return;
        }
        usb_tasks_started_ = true;
        xfer_done_ = xSemaphoreCreateBinary();

        usb_host_config_t host_cfg = {};
        host_cfg.skip_phy_setup = false;
        host_cfg.intr_flags     = ESP_INTR_FLAG_LEVEL1;
        esp_err_t err = usb_host_install(&host_cfg);
        if (err != ESP_OK) {
            char msg[48];
            std::snprintf(msg, sizeof(msg), "USB_INSTALL_ERR_%d", static_cast<int>(err));
            set_usb_status(msg);
            return;
        }
        xTaskCreatePinnedToCore(usb_daemon_task_trampoline, "usb_daemon", 4096, this, 5, &daemon_task_, 1);

        usb_host_client_config_t client_cfg = {};
        client_cfg.is_synchronous              = false;
        client_cfg.max_num_event_msg           = 5;
        client_cfg.async.client_event_callback = client_event_cb;
        client_cfg.async.callback_arg          = this;
        if (usb_host_client_register(&client_cfg, &client_hdl_) != ESP_OK ||
            usb_host_transfer_alloc(AILLIO_FRAME_LEN, 0, &xfer_) != ESP_OK) {
            set_usb_status("USB_CLIENT_ERR");
            return;
        }
        xTaskCreatePinnedToCore(usb_client_task_trampoline, "usb_client", 4096, this, 5, &client_task_, 1);
        set_usb_status("USB_HOST_WAITING");
        xTaskCreatePinnedToCore(usb_poll_task_trampoline,   "usb_poll",   6144, this, 3, &poll_task_,   1);
#endif
    }

    /**
     * @brief Called at 4Hz (every 250ms) from loop() to update simulated state
     *        when unplugged and push rolling chart history.
     */
    void poll_step(double now_sec) {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.timestamp_sec = now_sec;

        if (force_simulated_) {
            state_.mode     = "SIMULATED";
            state_.model    = "Simulated Aillio Bullet R2";
            state_.protocol = 2;
            std::snprintf(state_.usb_status, sizeof(state_.usb_status), "FORCED_SIM");
            if (state_.cycle_id == AILLIO_STATE_OFF && state_.heater_power == 0) {
                state_.cycle_id     = AILLIO_STATE_ROASTING;
                state_.heater_power = 7;
                state_.fan_speed    = 4;
                state_.drum_speed   = 9;
            }
            update_simulated_state(now_sec, state_);
        } else if (!device_connected_) {
            state_.mode              = "WAITING_USB";
            state_.model             = "Aillio Bullet (Not Connected)";
            state_.cycle_id          = AILLIO_STATE_OFF;
            state_.cycle             = "UNPLUGGED";
            state_.bean_temp_c       = 0.0f;
            state_.drum_temp_ibts_c  = 0.0f;
            state_.bean_ror_c_min    = 0.0f;
            state_.drum_ror_c_min    = 0.0f;
            state_.exhaust_temp_c    = 0.0f;
            state_.heater_power      = 0;
            state_.fan_speed         = 0;
            state_.drum_speed        = 0;
            state_.roast_stage       = "WAITING FOR ROASTER";
            state_.roast_stage_short = "NO ROASTER";
            state_.roast_stage_color = "#6b7280";
            state_.roast_progress_pct = 0.0f;
            std::snprintf(state_.roast_clock, sizeof(state_.roast_clock), "--:--");
            std::snprintf(state_.eta_drop_str, sizeof(state_.eta_drop_str), "--:--");
            return;
        }

        // Push to rolling chart history once per second (every 4th poll at 4Hz)
        if ((poll_counter_++ % 4) == 0) {
            state_.push_history(state_.bean_temp_c, state_.drum_temp_ibts_c, state_.bean_ror_c_min);
        }
    }

    bool dispatch_command(const std::string& action, int value, bool has_value,
                          std::vector<std::string>& out_hex_pkts) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (action == "target_drop" && has_value) {
            state_.target_drop_c = static_cast<float>(value);
            return true;
        }
        if (!state_.allow_write) {
            return false;
        }

        if (force_simulated_ || !device_connected_) {
            return apply_simulated_command(action, value, has_value, state_);
        }

        if (!is_valid_action(action, has_value)) {
            return false;
        }
        cmd_queue_.push_back(QueuedCmd{action, value, has_value});
        out_hex_pkts.push_back("aillio:" + action);
        return true;
    }

    BulletState snapshot() {
        std::lock_guard<std::mutex> lock(mutex_);
        return state_;
    }

    void update_board_metrics(float room_temp_c, float room_rh_pct, float bat_v, uint8_t bat_pct) {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.room_temp_c       = room_temp_c;
        state_.room_humidity_pct = room_rh_pct;
        state_.battery_v         = bat_v;
        state_.battery_pct       = bat_pct;
    }

    void update_probes(float bt_c, float et_c) {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.probe_bt_c = bt_c;
        state_.probe_et_c = et_c;
    }

    void set_allow_write(bool allow) {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.allow_write = allow;
        arm_pending_update_ = true;
    }

    void set_target_drop(float target_c) {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.target_drop_c = target_c;
    }

    void set_usb_mode_pref(const char* pref) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (std::strcmp(pref, "FORCE_HOST") == 0) {
            state_.usb_mode_pref = "FORCE_HOST";
            force_simulated_     = false;
            usb_host_enabled_    = true;
        } else if (std::strcmp(pref, "SIMULATED") == 0) {
            state_.usb_mode_pref = "SIMULATED";
            force_simulated_     = true;
        } else {
            state_.usb_mode_pref = "AUTO";
            force_simulated_     = false;
        }
    }

    void force_start_usb_host_tasks() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            usb_host_enabled_ = true;
            force_simulated_  = false;
        }
        start_usb_host_tasks();
    }

    bool usb_tasks_started() {
        std::lock_guard<std::mutex> lock(mutex_);
        return usb_tasks_started_;
    }

    void set_usb_status(const char* status) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!device_connected_) {
            std::snprintf(state_.usb_status, sizeof(state_.usb_status), "%s", status);
        }
    }

private:
    struct QueuedCmd {
        std::string action;
        int         value;
        bool        has_value;
    };

    static bool is_valid_action(const std::string& action, bool has_value) {
        if (action == "prs" || action == "heater_up" || action == "heater_down" ||
            action == "fan_up" || action == "fan_down" ||
            action == "drum_up" || action == "drum_down") {
            return true;
        }
        if (has_value && (action == "heater" || action == "fan" || action == "drum" || action == "preheat")) {
            return true;
        }
        return false;
    }

    std::mutex mutex_;
    BulletState state_;
    bool usb_host_enabled_   = true;
    bool usb_tasks_started_  = false;
    bool device_connected_   = false;
    bool force_simulated_    = false;
    bool arm_pending_update_ = false;
    uint32_t poll_counter_   = 0;
    std::vector<QueuedCmd> cmd_queue_;

#ifdef ARDUINO
    uint32_t t0_ms_ = 0;
    TaskHandle_t daemon_task_ = nullptr;
    TaskHandle_t client_task_ = nullptr;
    TaskHandle_t poll_task_   = nullptr;

    usb_host_client_handle_t client_hdl_ = nullptr;
    usb_device_handle_t      dev_hdl_    = nullptr;
    usb_transfer_t*          xfer_       = nullptr;
    SemaphoreHandle_t        xfer_done_  = nullptr;

    volatile uint8_t new_dev_addr_ = 0;
    volatile bool    dev_gone_     = false;

    uint8_t  ep_in_addr_    = 0;
    uint8_t  ep_out_addr_   = 0;
    bool     roaster_ready_ = false;
    aillio_t roaster_{};
    char     raw_a0_hex_[129]   = {0};
    char     raw_a1_hex_[129]   = {0};
    char     raw_a2_hex_[129]   = {0};
    char     raw_pkt1_hex_[129] = {0};
    char     raw_pkt2_hex_[129] = {0};

    static void to_hex(const uint8_t* data, size_t len, char* out_hex) {
        static constexpr char HEX_LUT[] = "0123456789abcdef";
        for (size_t i = 0; i < len; ++i) {
            out_hex[i * 2]     = HEX_LUT[(data[i] >> 4) & 0x0F];
            out_hex[i * 2 + 1] = HEX_LUT[data[i] & 0x0F];
        }
        out_hex[len * 2] = '\0';
    }

    static void usb_daemon_task_trampoline(void* arg) {
        static_cast<BulletUsbHost*>(arg)->usb_daemon_loop();
    }
    static void usb_client_task_trampoline(void* arg) {
        static_cast<BulletUsbHost*>(arg)->usb_client_loop();
    }
    static void usb_poll_task_trampoline(void* arg) {
        static_cast<BulletUsbHost*>(arg)->usb_poll_loop();
    }

    static void transfer_done_cb(usb_transfer_t* xfer) {
        auto* self = static_cast<BulletUsbHost*>(xfer->context);
        if (self && self->xfer_done_) {
            xSemaphoreGive(self->xfer_done_);
        }
    }

    static int transport_write(void* ctx, const uint8_t* buf, size_t len, uint32_t timeout_ms) {
        return static_cast<BulletUsbHost*>(ctx)->do_transfer(
            static_cast<BulletUsbHost*>(ctx)->ep_out_addr_,
            const_cast<uint8_t*>(buf), len, timeout_ms, false);
    }

    static int transport_read(void* ctx, uint8_t* buf, size_t len, uint32_t timeout_ms) {
        return static_cast<BulletUsbHost*>(ctx)->do_transfer(
            static_cast<BulletUsbHost*>(ctx)->ep_in_addr_,
            buf, len, timeout_ms, true);
    }

    static void transport_delay_ms(void* /*ctx*/, uint32_t ms) {
        vTaskDelay(pdMS_TO_TICKS(ms));
    }

    static uint32_t transport_now_ms(void* /*ctx*/) {
        return millis();
    }

    // The R2 ends each 64-byte frame with an empty packet; skip it and read the next frame.
    int do_transfer(uint8_t ep, uint8_t* buf, size_t len, uint32_t timeout_ms, bool in) {
        int rc = transfer_once(ep, buf, len, timeout_ms, in);
        if (in && rc == RC_EMPTY_PACKET) {
            rc = transfer_once(ep, buf, len, timeout_ms, in);
        }
        return rc;
    }

    static constexpr int RC_EMPTY_PACKET = -6;

    int transfer_once(uint8_t ep, uint8_t* buf, size_t len, uint32_t timeout_ms, bool in) {
        if (!dev_hdl_ || !ep || !xfer_ || len == 0 || len > AILLIO_FRAME_LEN || dev_gone_) {
            return -1;
        }
        if (!in) {
            std::memcpy(xfer_->data_buffer, buf, len);
        }
        xfer_->device_handle    = dev_hdl_;
        xfer_->bEndpointAddress = ep;
        xfer_->callback         = transfer_done_cb;
        xfer_->context          = this;
        xfer_->num_bytes        = in ? AILLIO_FRAME_LEN : len;
        xfer_->timeout_ms       = timeout_ms;

        xSemaphoreTake(xfer_done_, 0);
        if (usb_host_transfer_submit(xfer_) != ESP_OK) {
            return -2;
        }
        if (xSemaphoreTake(xfer_done_, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
            usb_host_endpoint_halt(dev_hdl_, ep);
            usb_host_endpoint_flush(dev_hdl_, ep);
            xSemaphoreTake(xfer_done_, portMAX_DELAY);
            usb_host_endpoint_clear(dev_hdl_, ep);
            return -3;
        }
        if (xfer_->status != USB_TRANSFER_STATUS_COMPLETED) {
            usb_host_endpoint_halt(dev_hdl_, ep);
            usb_host_endpoint_flush(dev_hdl_, ep);
            usb_host_endpoint_clear(dev_hdl_, ep);
            return -4;
        }
        if (in && xfer_->actual_num_bytes == 0) {
            return RC_EMPTY_PACKET;
        }
        if (xfer_->actual_num_bytes != static_cast<int>(len)) {
            return -5;
        }
        if (in) {
            std::memcpy(buf, xfer_->data_buffer, len);
            if (len == AILLIO_FRAME_LEN) {
                if (roaster_.model == AILLIO_MODEL_R2) {
                    if (buf[0] == 0xA0)      to_hex(buf, len, raw_a0_hex_);
                    else if (buf[0] == 0xA1) to_hex(buf, len, raw_a1_hex_);
                    else if (buf[0] == 0xA2) to_hex(buf, len, raw_a2_hex_);
                } else {
                    if (buf[41] == 0x0A) to_hex(buf, len, raw_pkt1_hex_);
                    else                 to_hex(buf, len, raw_pkt2_hex_);
                }
            }
        }
        return 0;
    }

    void usb_daemon_loop() {
        g_usb_daemon_task = xTaskGetCurrentTaskHandle();
        for (;;) {
            uint32_t event_flags = 0;
            usb_host_lib_handle_events(portMAX_DELAY, &event_flags);
        }
    }

    static void client_event_cb(const usb_host_client_event_msg_t* event_msg, void* arg) {
        auto* self = static_cast<BulletUsbHost*>(arg);
        if (event_msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) {
            self->new_dev_addr_ = event_msg->new_dev.address;
        } else if (event_msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE) {
            self->dev_gone_ = true;
        }
    }

    void usb_client_loop() {
        for (;;) {
            usb_host_client_handle_events(client_hdl_, portMAX_DELAY);
        }
    }

    bool find_endpoints(const usb_config_desc_t* cfg) {
        int offset = 0;
        const usb_intf_desc_t* intf = usb_parse_interface_descriptor(
            cfg, AILLIO_USB_INTERFACE, AILLIO_USB_ALT_SETTING, &offset);
        if (!intf) return false;

        ep_in_addr_ = ep_out_addr_ = 0;
        for (int i = 0; i < intf->bNumEndpoints; i++) {
            int ep_offset = offset;
            const usb_ep_desc_t* ep = usb_parse_endpoint_descriptor_by_index(
                intf, i, cfg->wTotalLength, &ep_offset);
            if (!ep) continue;
            const uint8_t type = ep->bmAttributes & 0x03;
            if (type != 2 && type != 3) continue; // bulk or interrupt
            if (ep->bEndpointAddress & 0x80) {
                if (!ep_in_addr_) ep_in_addr_ = ep->bEndpointAddress;
            } else if (!ep_out_addr_) {
                ep_out_addr_ = ep->bEndpointAddress;
            }
        }
        return ep_in_addr_ && ep_out_addr_;
    }

    void attach_device(uint8_t dev_addr) {
        if (usb_host_device_open(client_hdl_, dev_addr, &dev_hdl_) != ESP_OK) {
            dev_hdl_ = nullptr;
            set_usb_status("USB_OPEN_ERR");
            return;
        }
        const usb_device_desc_t* desc = nullptr;
        if (usb_host_get_device_descriptor(dev_hdl_, &desc) != ESP_OK || !desc) {
            usb_host_device_close(client_hdl_, dev_hdl_);
            dev_hdl_ = nullptr;
            set_usb_status("USB_DESC_ERR");
            return;
        }

        const aillio_model_t model = aillio_model_from_vid_pid(desc->idVendor, desc->idProduct);
        if (model == AILLIO_MODEL_UNKNOWN) {
            char msg[48];
            std::snprintf(msg, sizeof(msg), "OTHER_VID_%04X_%04X", desc->idVendor, desc->idProduct);
            set_usb_status(msg);
            usb_host_device_close(client_hdl_, dev_hdl_);
            dev_hdl_ = nullptr;
            return;
        }

        const usb_config_desc_t* cfg = nullptr;
        if (usb_host_get_active_config_descriptor(dev_hdl_, &cfg) != ESP_OK || !find_endpoints(cfg)) {
            usb_host_device_close(client_hdl_, dev_hdl_);
            dev_hdl_ = nullptr;
            set_usb_status("USB_NO_ENDPOINTS");
            return;
        }

        if (usb_host_interface_claim(client_hdl_, dev_hdl_, AILLIO_USB_INTERFACE, AILLIO_USB_ALT_SETTING) != ESP_OK) {
            usb_host_device_close(client_hdl_, dev_hdl_);
            dev_hdl_ = nullptr;
            ep_in_addr_ = ep_out_addr_ = 0;
            set_usb_status("USB_CLAIM_ERR");
            return;
        }

        const aillio_transport_t transport = {
            this,
            transport_write,
            transport_read,
            transport_delay_ms,
            transport_now_ms
        };
        if (aillio_init(&roaster_, &transport, model) != AILLIO_OK) {
            usb_host_interface_release(client_hdl_, dev_hdl_, AILLIO_USB_INTERFACE);
            usb_host_device_close(client_hdl_, dev_hdl_);
            dev_hdl_ = nullptr;
            ep_in_addr_ = ep_out_addr_ = 0;
            set_usb_status("AILLIO_INIT_ERR");
            return;
        }

        bool allow_w = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            allow_w           = state_.allow_write;
            device_connected_ = true;
            state_.mode       = "LIVE_USB";
            std::snprintf(state_.usb_status, sizeof(state_.usb_status), "LIVE_USB_%04X", desc->idProduct);
            if (model == AILLIO_MODEL_R2) {
                state_.protocol = 2;
                state_.model    = "Aillio Bullet R2";
            } else if (model == AILLIO_MODEL_R1_REV3) {
                state_.protocol = 1;
                state_.model    = "Aillio Bullet R1 IBTS";
            } else {
                state_.protocol = 1;
                state_.model    = "Aillio Bullet R1";
            }
        }

        aillio_arm(&roaster_, allow_w ? AILLIO_ARM_CONTROL : AILLIO_ARM_READ);
        roaster_ready_ = true;
    }

    void detach_device() {
        roaster_ready_ = false;
        aillio_shutdown(&roaster_);
        if (dev_hdl_) {
            if (ep_in_addr_) {
                usb_host_interface_release(client_hdl_, dev_hdl_, AILLIO_USB_INTERFACE);
            }
            usb_host_device_close(client_hdl_, dev_hdl_);
            dev_hdl_ = nullptr;
        }
        ep_in_addr_ = ep_out_addr_ = 0;
        dev_gone_ = false;

        std::lock_guard<std::mutex> lock(mutex_);
        device_connected_ = false;
        cmd_queue_.clear();
        std::snprintf(state_.usb_status, sizeof(state_.usb_status), "USB_DETACHED_WAITING");
    }

    void execute_command(const QueuedCmd& cmd) {
        if (!roaster_ready_) return;

        if (cmd.action == "prs") {
            aillio_prs(&roaster_);
            return;
        }
        if (cmd.action == "heater_up") {
            aillio_heater_step(&roaster_, +1);
            return;
        }
        if (cmd.action == "heater_down") {
            aillio_heater_step(&roaster_, -1);
            return;
        }
        if (cmd.action == "fan_up") {
            aillio_fan_step(&roaster_, +1);
            return;
        }
        if (cmd.action == "fan_down") {
            aillio_fan_step(&roaster_, -1);
            return;
        }
        if (cmd.action == "drum_up") {
            aillio_drum_step(&roaster_, +1);
            return;
        }
        if (cmd.action == "drum_down") {
            aillio_drum_step(&roaster_, -1);
            return;
        }
        if (cmd.action == "drum" && cmd.has_value) {
            aillio_drum_set(&roaster_, static_cast<uint8_t>(cmd.value));
            return;
        }
        if (cmd.action == "preheat" && cmd.has_value) {
            aillio_set_preheat_c(&roaster_, static_cast<uint16_t>(cmd.value));
            return;
        }

        aillio_snapshot_t snap;
        if (aillio_snapshot(&roaster_, &snap) != AILLIO_OK || !snap.valid) return;

        if (cmd.action == "heater" && cmd.has_value) {
            int max_p  = (roaster_.model == AILLIO_MODEL_R2) ? 14 : 9;
            int target = cmd.value < 0 ? 0 : (cmd.value > max_p ? max_p : cmd.value);
            int cur    = static_cast<int>(snap.heater);
            int delta  = (target > cur) ? +1 : -1;
            int steps  = std::abs(target - cur);
            for (int i = 0; i < steps; ++i) {
                aillio_heater_step(&roaster_, delta);
                vTaskDelay(pdMS_TO_TICKS(AILLIO_STEP_GAP_MS + 10));
            }
        } else if (cmd.action == "fan" && cmd.has_value) {
            int target = cmd.value < 1 ? 1 : (cmd.value > 12 ? 12 : cmd.value);
            int cur    = static_cast<int>(snap.fan);
            int delta  = (target > cur) ? +1 : -1;
            int steps  = std::abs(target - cur);
            for (int i = 0; i < steps; ++i) {
                aillio_fan_step(&roaster_, delta);
                vTaskDelay(pdMS_TO_TICKS(AILLIO_STEP_GAP_MS + 10));
            }
        }
    }

    void usb_poll_loop() {
        for (;;) {
            uint32_t wait_ms = 250;
            if (dev_gone_) {
                detach_device();
            }
            if (new_dev_addr_) {
                const uint8_t addr = new_dev_addr_;
                new_dev_addr_ = 0;
                if (!dev_hdl_) {
                    attach_device(addr);
                }
            }

            if (roaster_ready_) {
                // Sync arm level if allow_write changed
                bool arm_upd = false;
                bool allow_w = false;
                std::vector<QueuedCmd> pending;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (arm_pending_update_) {
                        arm_pending_update_ = false;
                        arm_upd = true;
                        allow_w = state_.allow_write;
                    }
                    if (!cmd_queue_.empty()) {
                        pending.swap(cmd_queue_);
                    }
                }
                if (arm_upd) {
                    aillio_arm(&roaster_, allow_w ? AILLIO_ARM_CONTROL : AILLIO_ARM_READ);
                }
                for (const auto& cmd : pending) {
                    execute_command(cmd);
                }

                const aillio_err_t err = aillio_poll(&roaster_);
                if (err == AILLIO_OK) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    apply_aillio_session(roaster_, state_);
                    std::memcpy(state_.raw_a0_hex,   raw_a0_hex_,   sizeof(state_.raw_a0_hex));
                    std::memcpy(state_.raw_a1_hex,   raw_a1_hex_,   sizeof(state_.raw_a1_hex));
                    std::memcpy(state_.raw_a2_hex,   raw_a2_hex_,   sizeof(state_.raw_a2_hex));
                    std::memcpy(state_.raw_pkt1_hex, raw_pkt1_hex_, sizeof(state_.raw_pkt1_hex));
                    std::memcpy(state_.raw_pkt2_hex, raw_pkt2_hex_, sizeof(state_.raw_pkt2_hex));
                    state_.mode = "LIVE_USB";
                }
                // The R2 streams frames by itself: read straight on, or stale ones queue up.
                if (roaster_.model == AILLIO_MODEL_R2 && err >= AILLIO_OK) {
                    wait_ms = 5;
                }
            }

            vTaskDelay(pdMS_TO_TICKS(wait_ms));
        }
    }
#endif
};

} // namespace bulletspy
