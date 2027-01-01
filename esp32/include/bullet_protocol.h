#pragma once
/**
 * @file bullet_protocol.h
 * @brief Application-layer BulletSpy telemetry state, roast stage classifier,
 *        curve-aware ETA countdown, simulated demo synthesizer, and JSON
 *        serializer. All Aillio Bullet R1/R2 USB wire protocol encoding,
 *        decoding, and CRC-32 handling is delegated to AillioLib (MIT).
 *
 * SPDX-License-Identifier: PolyForm-Shield-1.0.0
 * Copyright (c) 2026 Beanzilla Coffee Worldwide LLC. All rights reserved.
 * Required Notice: Copyright (c) 2026 Beanzilla Coffee Worldwide LLC. All rights reserved. Beanzilla, Beanzilla Coffee Worldwide, the Beanzilla Kaiju logo, and BulletSpy are trademarks of Beanzilla Coffee Worldwide LLC.
 */

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "aillio/aillio.h"

namespace bulletspy {

static constexpr size_t HISTORY_MAX_POINTS = 240; // 4 minutes @ 1Hz

struct RoastStageInfo {
    const char* stage;
    const char* stage_short;
    const char* stage_desc;
    const char* stage_color;
    float       progress_pct;
};

struct BulletState {
    double      timestamp_sec      = 0.0;
    const char* mode               = "SIMULATED";
    const char* model              = "Simulated Aillio Bullet R2";
    uint8_t     protocol           = 2;
    bool        allow_write        = false;
    const char* usb_mode_pref      = "AUTO";           // "AUTO", "FORCE_HOST", "SIMULATED"
    char        usb_status[48]     = "INIT";           // Live USB Host diagnostic status

    uint8_t     cycle_id           = 0x00;
    const char* cycle              = "OFF";
    uint8_t     minutes            = 0;
    uint8_t     seconds            = 0;
    char        roast_clock[8]     = "00:00";

    // Core temperatures & RoR
    float       drum_temp_ibts_c   = 0.0f;
    float       drum_ror_c_min     = 0.0f;
    float       bean_temp_c        = 0.0f;
    float       bean_ror_c_min     = 0.0f;
    float       exhaust_temp_c     = 0.0f;
    float       inlet_temp_c       = 0.0f;
    float       hot_air_temp_c     = 0.0f;
    float       ibts_ambient_c     = 0.0f;

    // Setpoints & mechanical speeds
    uint8_t     heater_power       = 0;
    uint8_t     fan_speed          = 1;
    uint8_t     drum_speed         = 1;
    uint16_t    fan_rpm            = 0;
    uint16_t    drum_rpm           = 0;
    uint16_t    ibts_fan_rpm       = 0;
    uint16_t    induction_fan_rpm  = 0;

    // Electrical / R2 power metrics
    float       voltage_v          = 0.0f;
    float       current_a          = 0.0f;
    float       active_power_w     = 0.0f;
    uint16_t    power_setpoint_w   = 0;
    float       line_freq_hz       = 0.0f;
    float       igbt_temp1_c       = 0.0f;
    float       igbt_temp2_c       = 0.0f;
    float       energy_used_wh     = 0.0f;

    // Environment & events
    float       diff_pressure_pa   = 0.0f;
    float       pressure_hpa       = 0.0f;
    float       humidity_pct       = 0.0f;
    uint8_t     crack_count        = 0;
    uint8_t     error_counts       = 0;

    // Board ambient / power metrics (optional per hardware target)
    float       room_temp_c        = 24.0f;
    float       room_humidity_pct  = 45.0f;
    float       battery_v          = 0.0f;
    uint8_t     battery_pct        = 0;
    float       target_drop_c      = 210.0f;

    // Board-mounted thermocouples (BeanzillaBoard); NAN when absent or faulted
    float       probe_bt_c         = NAN;
    float       probe_et_c         = NAN;

    // Curve-aware Estimated Time to Drop (ETA countdown)
    int         eta_drop_seconds   = -1;
    char        eta_drop_str[16]   = "--:--";
    float       eta_smoothed_sec   = -1.0f;

    // Roast stage classification
    const char* roast_stage        = "IDLE / STANDBY";
    const char* roast_stage_short  = "STANDBY";
    const char* roast_stage_desc   = "Roaster idle - waiting for preheat";
    const char* roast_stage_color  = "#6b7280";
    float       roast_progress_pct = 0.0f;

    // Raw packet hex inspector (retained for dashboard JSON compatibility)
    char        raw_pkt1_hex[129]  = {0};
    char        raw_pkt2_hex[129]  = {0};
    char        raw_a0_hex[129]    = {0};
    char        raw_a1_hex[129]    = {0};
    char        raw_a2_hex[129]    = {0};

    // Rolling history buffer for the curve plot
    float       hist_bt[HISTORY_MAX_POINTS]   = {0};
    float       hist_ibts[HISTORY_MAX_POINTS] = {0};
    float       hist_ror[HISTORY_MAX_POINTS]  = {0};
    size_t      hist_count                    = 0;
    size_t      hist_head                     = 0;

    void push_history(float bt, float ibts, float ror) {
        hist_bt[hist_head]   = bt;
        hist_ibts[hist_head] = ibts;
        hist_ror[hist_head]  = ror;
        hist_head = (hist_head + 1) % HISTORY_MAX_POINTS;
        if (hist_count < HISTORY_MAX_POINTS) {
            hist_count++;
        }
    }
};

inline const char* map_cycle_state(uint8_t cycle_id) {
    switch (cycle_id) {
        case AILLIO_STATE_OFF:            return "OFF";
        case AILLIO_STATE_PREHEATING:     return "PREHEATING";
        case AILLIO_STATE_STABILIZING:    return "STABILIZING";
        case AILLIO_STATE_CHARGE:         return "CHARGE";
        case AILLIO_STATE_ROASTING:       return "ROASTING";
        case AILLIO_STATE_COOLDOWN:       return "COOLDOWN";
        case AILLIO_STATE_COOLING:        return "COOLING";
        case AILLIO_STATE_SHUTDOWN:       return "SHUTDOWN";
        case AILLIO_STATE_POWER_ON_RESET: return "POWER_ON_RESET";
        default:                          return "UNKNOWN";
    }
}

/**
 * @brief Maps bean temperature (°C) and roaster cycle state into a human-readable
 *        roast level / chemical phase label, description, color, and progress %.
 */
inline RoastStageInfo compute_roast_stage(float bean_temp_c, uint8_t cycle_id = AILLIO_STATE_ROASTING) {
    float raw_pct = ((bean_temp_c - 90.0f) / (232.0f - 90.0f)) * 100.0f;
    if (raw_pct < 0.0f) raw_pct = 0.0f;
    if (raw_pct > 100.0f) raw_pct = 100.0f;
    float progress_pct = std::round(raw_pct * 10.0f) / 10.0f;

    if (cycle_id == AILLIO_STATE_OFF || cycle_id == AILLIO_STATE_SHUTDOWN || cycle_id == AILLIO_STATE_POWER_ON_RESET) {
        return {"IDLE / STANDBY", "STANDBY", "Roaster idle — waiting for preheat", "#6b7280", 0.0f};
    }
    if (cycle_id == AILLIO_STATE_PREHEATING || cycle_id == AILLIO_STATE_STABILIZING) {
        return {"PREHEATING DRUM", "PREHEAT", "Thermal soak — bringing drum to charge setpoint", "#f59e0b", 0.0f};
    }
    if (cycle_id == AILLIO_STATE_CHARGE) {
        return {"PREHEAT COMPLETE // CHARGE", "CHARGE READY", "Preheat complete — ready to drop green beans!", "#10b981", 0.0f};
    }
    if (cycle_id == AILLIO_STATE_COOLDOWN || cycle_id == AILLIO_STATE_COOLING) {
        return {"COOLING BEANS", "COOLING", "Roast dropped — cooling tray active", "#3b82f6", 100.0f};
    }

    if (bean_temp_c < 150.0f) {
        return {"DRYING PHASE", "DRYING", "Endothermic moisture evaporation (<150°C)", "#10b981", progress_pct};
    }
    if (bean_temp_c < 175.0f) {
        return {"YELLOWING / MAILLARD", "MAILLARD", "Browning reactions & bread/hay aromas (150–175°C)", "#eab308", progress_pct};
    }
    if (bean_temp_c < 196.0f) {
        return {"CARAMELIZATION (PRE-FC)", "PRE-1ST CRACK", "Sucrose caramelization, approaching First Crack (175–196°C)", "#f59e0b", progress_pct};
    }
    if (bean_temp_c < 205.0f) {
        return {"FIRST CRACK (CINNAMON / LIGHT)", "FIRST CRACK", "Exothermic steam pop — Light / New England roast (196–205°C)", "#f97316", progress_pct};
    }
    if (bean_temp_c < 214.0f) {
        return {"CITY ROAST (MEDIUM-LIGHT)", "CITY", "1st Crack clearing — bright, balanced origin character (205–214°C)", "#ea580c", progress_pct};
    }
    if (bean_temp_c < 220.0f) {
        return {"CITY+ / FULL CITY (MEDIUM)", "FULL CITY", "Edge of 2nd Crack — rich body & chocolate/caramel (214–220°C)", "#ef4444", progress_pct};
    }
    if (bean_temp_c < 226.0f) {
        return {"FULL CITY+ / VIENNA (MED-DARK)", "VIENNA", "Rolling 2nd Crack — surface oil droplets (220–226°C)", "#dc2626", progress_pct};
    }
    if (bean_temp_c < 232.0f) {
        return {"FRENCH ROAST (DARK)", "FRENCH", "Heavy roast character, smoky sugars & glossy oils (226–232°C)", "#a855f7", progress_pct};
    }
    return {"ITALIAN / DARK+ (DROP NOW!)", "ITALIAN / DROP!", "High carbonization risk (>232°C) — Drop immediately!", "#ec4899", 100.0f};
}

/**
 * @brief Computes a physics-aware Estimated Time to Drop (ETA countdown).
 */
inline void update_eta_to_drop(BulletState& st) {
    if (st.cycle_id != AILLIO_STATE_ROASTING) {
        st.eta_drop_seconds = -1;
        st.eta_smoothed_sec = -1.0f;
        if (st.cycle_id == AILLIO_STATE_PREHEATING || st.cycle_id == AILLIO_STATE_STABILIZING) {
            std::snprintf(st.eta_drop_str, sizeof(st.eta_drop_str), "PREHT");
        } else if (st.cycle_id == AILLIO_STATE_CHARGE) {
            std::snprintf(st.eta_drop_str, sizeof(st.eta_drop_str), "READY");
        } else if (st.cycle_id == AILLIO_STATE_COOLDOWN || st.cycle_id == AILLIO_STATE_COOLING) {
            st.eta_drop_seconds = 0;
            std::snprintf(st.eta_drop_str, sizeof(st.eta_drop_str), "COOL");
        } else {
            std::snprintf(st.eta_drop_str, sizeof(st.eta_drop_str), "--:--");
        }
        return;
    }

    const float delta_t = st.target_drop_c - st.bean_temp_c;
    if (delta_t <= 0.0f) {
        st.eta_drop_seconds = 0;
        st.eta_smoothed_sec = 0.0f;
        std::snprintf(st.eta_drop_str, sizeof(st.eta_drop_str), "DROP!");
        return;
    }

    float ror_live = st.bean_ror_c_min;
    if (st.hist_count >= 3) {
        size_t window = st.hist_count < 10 ? st.hist_count : 10;
        float sum_ror = 0.0f;
        for (size_t i = 0; i < window; ++i) {
            size_t idx = (st.hist_head + HISTORY_MAX_POINTS - 1 - i) % HISTORY_MAX_POINTS;
            sum_ror += st.hist_ror[idx];
        }
        float ror_hist_mean = sum_ror / static_cast<float>(window);
        ror_live = 0.60f * ror_live + 0.40f * ror_hist_mean;
    }

    const int elapsed_sec = static_cast<int>(st.minutes) * 60 + static_cast<int>(st.seconds);
    const float power_factor = 1.0f - 0.025f * (static_cast<float>(st.heater_power ? st.heater_power : 7) - 7.0f);
    const float baseline_total_sec = (540.0f + (st.target_drop_c - 210.0f) * 6.5f) * power_factor;
    float baseline_rem_sec = baseline_total_sec - static_cast<float>(elapsed_sec);
    if (baseline_rem_sec < 45.0f) baseline_rem_sec = 45.0f;

    float raw_eta_sec = baseline_rem_sec;

    if (ror_live > 1.2f) {
        float r_now = ror_live > 24.0f ? 24.0f : ror_live;
        float r_terminal = 0.55f * r_now;
        if (r_terminal < 4.5f) r_terminal = 4.5f;
        if (r_terminal > 9.5f) r_terminal = 9.5f;

        float taper = delta_t / 45.0f;
        if (taper < 0.0f) taper = 0.0f;
        if (taper > 1.0f) taper = 1.0f;

        float r_end = (1.0f - taper) * r_now + taper * r_terminal;
        float r_eff = 0.5f * (r_now + r_end);
        float curve_eta_sec = (delta_t / r_eff) * 60.0f;

        float alpha = (r_now - 1.2f) / 2.3f;
        if (elapsed_sec >= 90) alpha = 1.0f;
        if (alpha < 0.0f) alpha = 0.0f;
        if (alpha > 1.0f) alpha = 1.0f;

        raw_eta_sec = (1.0f - alpha) * baseline_rem_sec + alpha * curve_eta_sec;
    }

    if (raw_eta_sec < 1.0f) raw_eta_sec = 1.0f;
    if (raw_eta_sec > 1800.0f) raw_eta_sec = 1800.0f;

    if (st.eta_smoothed_sec <= 0.0f) {
        st.eta_smoothed_sec = raw_eta_sec;
    } else {
        st.eta_smoothed_sec = 0.30f * raw_eta_sec + 0.70f * st.eta_smoothed_sec;
    }

    st.eta_drop_seconds = static_cast<int>(std::round(st.eta_smoothed_sec));
    unsigned int rem_m = static_cast<unsigned int>(st.eta_drop_seconds / 60);
    unsigned int rem_s = static_cast<unsigned int>(st.eta_drop_seconds % 60);
    if (rem_m > 99u) rem_m = 99u;
    std::snprintf(st.eta_drop_str, sizeof(st.eta_drop_str), "-%02u:%02u", rem_m, rem_s);
}

inline void update_roast_stage_and_eta(BulletState& st) {
    RoastStageInfo info = compute_roast_stage(st.bean_temp_c, st.cycle_id);
    st.roast_stage        = info.stage;
    st.roast_stage_short  = info.stage_short;
    st.roast_stage_desc   = info.stage_desc;
    st.roast_stage_color  = info.stage_color;
    st.roast_progress_pct = info.progress_pct;
    update_eta_to_drop(st);
}

/**
 * @brief Maps decoded AillioLib session state into BulletSpy's BulletState.
 */
inline void apply_aillio_session(const aillio_t& r, BulletState& st) {
    aillio_snapshot_t snap;
    if (aillio_snapshot(&r, &snap) == AILLIO_OK && snap.valid) {
        st.cycle_id = static_cast<uint8_t>(snap.state);
        st.cycle    = map_cycle_state(st.cycle_id);
        st.minutes  = snap.roast_min;
        st.seconds  = snap.roast_sec;
        std::snprintf(st.roast_clock, sizeof(st.roast_clock), "%02u:%02u", st.minutes, st.seconds);
        st.heater_power = snap.heater;
        st.fan_speed    = snap.fan;
        st.drum_speed   = snap.drum;
    }

    if (r.model == AILLIO_MODEL_R2) {
        st.protocol = 2;
        aillio_r2_frame_a0_t a0;
        if (aillio_r2_get_a0(&r, &a0) == AILLIO_OK) {
            st.drum_temp_ibts_c = std::round(a0.ibts_bt_c * 10.0f) / 10.0f;
            st.drum_ror_c_min   = std::round(a0.ibts_bt_ror * 10.0f) / 10.0f;
            st.ibts_ambient_c   = std::round(a0.ibts_ambient_c * 10.0f) / 10.0f;
            st.bean_temp_c      = std::round(a0.probe_c * 10.0f) / 10.0f;
            st.bean_ror_c_min   = std::round(a0.probe_ror * 10.0f) / 10.0f;
            // R2 0xA0 energy field (bytes 24..27) is cumulative Joules (Watt-seconds)
            st.energy_used_wh   = std::round((a0.energy / 3600.0f) * 10.0f) / 10.0f;
            st.diff_pressure_pa = std::round(a0.diff_air_pressure_pa * 100.0f) / 100.0f;
            st.fan_rpm          = a0.exhaust_fan_rpm;
            st.inlet_temp_c     = a0.inlet_air_c_x10 / 10.0f;
            st.hot_air_temp_c   = a0.hot_air_c_x10 / 10.0f;
            st.exhaust_temp_c   = a0.exhaust_air_c_x10 / 10.0f;
            st.pressure_hpa     = a0.abs_pressure_hpa_x10 / 10.0f;
            st.humidity_pct     = a0.humidity_pct_x10 / 10.0f;
            st.crack_count      = a0.fc_detected_count;
        }
        aillio_r2_frame_a1_t a1;
        if (aillio_r2_get_a1(&r, &a1) == AILLIO_OK) {
            st.error_counts      = a1.active_error_count;
            st.induction_fan_rpm = a1.induction_fan1_rpm;
            st.ibts_fan_rpm      = a1.ibts_cooling_fan_rpm;
            st.drum_rpm          = a1.drum_rpm;
        }
        aillio_r2_frame_a2_t a2;
        if (aillio_r2_get_a2(&r, &a2) == AILLIO_OK) {
            st.power_setpoint_w = a2.target_power_w;
            st.line_freq_hz     = a2.mains_freq_hz_x100 / 100.0f;
            st.igbt_temp1_c     = a2.igbt_temp1_c_x10 / 10.0f;
            st.igbt_temp2_c     = a2.igbt_temp2_c_x10 / 10.0f;
            st.active_power_w   = a2.active_power_w_x10 / 10.0f;
            st.voltage_v        = a2.mains_voltage_v_x10 / 10.0f;
            st.current_a        = a2.mains_current_a_x1000 / 1000.0f;
            if (a2.energy_wh > 0) {
                st.energy_used_wh = static_cast<float>(a2.energy_wh);
            }
        }
    } else if (r.model == AILLIO_MODEL_R1 || r.model == AILLIO_MODEL_R1_REV3) {
        st.protocol = 1;
        aillio_r1_status1_t s1;
        if (aillio_r1_get_status1(&r, &s1) == AILLIO_OK) {
            st.drum_temp_ibts_c  = std::round(s1.bt * 10.0f) / 10.0f;
            st.drum_ror_c_min    = std::round(s1.bt_ror * 10.0f) / 10.0f;
            st.bean_temp_c       = std::round(s1.dt * 10.0f) / 10.0f;
            st.bean_ror_c_min    = std::round(s1.bt_ror * 10.0f) / 10.0f;
            st.exhaust_temp_c    = std::round(s1.exitt * 10.0f) / 10.0f;
            st.fan_rpm           = static_cast<uint16_t>(s1.fan_rpm > 0 ? s1.fan_rpm : 0);
            st.voltage_v         = static_cast<float>(s1.voltage);
            st.induction_fan_rpm = static_cast<uint16_t>(s1.coil_fan > 0 ? s1.coil_fan : 0);
        }
    }

    update_roast_stage_and_eta(st);
}

/**
 * @brief Synthesizes realistic simulated roast telemetry when unplugged.
 */
inline void update_simulated_state(double elapsed_sec, BulletState& st) {
    uint32_t roast_sec = static_cast<uint32_t>(elapsed_sec) % 600;
    st.minutes = static_cast<uint8_t>(roast_sec / 60);
    st.seconds = static_cast<uint8_t>(roast_sec % 60);
    std::snprintf(st.roast_clock, sizeof(st.roast_clock), "%02u:%02u", st.minutes, st.seconds);

    float bt            = std::round((182.0f + 42.0f * std::sin(elapsed_sec / 35.0)) * 10.0f) / 10.0f;
    float bt_ror        = std::round(((42.0f / 35.0f) * 60.0f * std::cos(elapsed_sec / 35.0) * 0.2f) * 10.0f) / 10.0f;
    float ibts          = std::round((bt + 21.5f + 3.5f * std::cos(elapsed_sec / 12.0)) * 10.0f) / 10.0f;
    float ibts_ror      = std::round((bt_ror + 1.4f * std::sin(elapsed_sec / 15.0)) * 10.0f) / 10.0f;
    float exhaust       = std::round((bt - 42.0f) * 10.0f) / 10.0f;
    float inlet         = std::round((28.5f + 1.2f * std::sin(elapsed_sec / 40.0)) * 10.0f) / 10.0f;
    float hot_air       = std::round((ibts + 45.0f) * 10.0f) / 10.0f;
    float energy_wh     = std::round(((roast_sec / 600.0f) * 420.0f) * 10.0f) / 10.0f;
    float diff_pressure = std::round((18.5f + 2.1f * std::sin(elapsed_sec / 8.0)) * 100.0f) / 100.0f;

    if (!st.heater_power && st.cycle_id == AILLIO_STATE_OFF) {
        st.heater_power = 7;
    }
    if (!st.fan_speed)  st.fan_speed  = 4;
    if (!st.drum_speed) st.drum_speed = 9;
    if (!st.cycle_id)   st.cycle_id   = AILLIO_STATE_ROASTING;

    st.cycle             = map_cycle_state(st.cycle_id);
    st.drum_temp_ibts_c  = ibts;
    st.drum_ror_c_min    = ibts_ror;
    st.ibts_ambient_c    = 34.2f;
    st.bean_temp_c       = bt;
    st.bean_ror_c_min    = bt_ror;
    st.energy_used_wh    = energy_wh;
    st.diff_pressure_pa  = diff_pressure;
    st.fan_rpm           = static_cast<uint16_t>(1420 + st.fan_speed * 110);
    st.inlet_temp_c      = inlet;
    st.hot_air_temp_c    = hot_air;
    st.exhaust_temp_c    = exhaust;
    st.pressure_hpa      = 1013.2f;
    st.humidity_pct      = 44.5f;
    st.crack_count       = (bt > 196.0f) ? 12 : 0;

    st.error_counts      = 0;
    st.induction_fan_rpm = 2850;
    st.ibts_fan_rpm      = 4100;
    st.drum_rpm          = static_cast<uint16_t>(52 + st.drum_speed * 6);

    uint16_t watts = static_cast<uint16_t>(st.heater_power * 220);
    float volts    = std::round((238.4f + 0.8f * std::sin(elapsed_sec / 5.0)) * 10.0f) / 10.0f;
    float amps     = (volts > 0.0f) ? (std::round((watts / volts) * 100.0f) / 100.0f) : 0.0f;
    st.power_setpoint_w = watts;
    st.active_power_w   = static_cast<float>(watts);
    st.line_freq_hz     = 60.00f;
    st.igbt_temp1_c     = 46.2f;
    st.igbt_temp2_c     = 44.8f;
    st.voltage_v        = volts;
    st.current_a        = amps;

    update_roast_stage_and_eta(st);
}

/**
 * @brief Applies a control action to simulated state when running unplugged.
 */
inline bool apply_simulated_command(const std::string& action, int value, bool has_value, BulletState& st) {
    if (!st.allow_write) return false;
    const int max_p = (st.protocol == 2) ? 14 : 9;

    if (action == "prs") {
        static constexpr uint8_t SEQ[5] = {
            AILLIO_STATE_OFF, AILLIO_STATE_PREHEATING, AILLIO_STATE_CHARGE,
            AILLIO_STATE_ROASTING, AILLIO_STATE_COOLING
        };
        uint8_t nxt = AILLIO_STATE_ROASTING;
        for (size_t i = 0; i < 5; ++i) {
            if (SEQ[i] == st.cycle_id) {
                nxt = SEQ[(i + 1) % 5];
                break;
            }
        }
        st.cycle_id = nxt;
        st.cycle    = map_cycle_state(nxt);
        return true;
    }
    if (action == "heater_up" || action == "heater_down") {
        int next_p = static_cast<int>(st.heater_power) + ((action == "heater_up") ? 1 : -1);
        if (next_p < 0) next_p = 0;
        if (next_p > max_p) next_p = max_p;
        st.heater_power = static_cast<uint8_t>(next_p);
        return true;
    }
    if (action == "heater" && has_value) {
        int target = value < 0 ? 0 : (value > max_p ? max_p : value);
        st.heater_power = static_cast<uint8_t>(target);
        return true;
    }
    if (action == "fan_up" || action == "fan_down") {
        int next_f = static_cast<int>(st.fan_speed) + ((action == "fan_up") ? 1 : -1);
        if (next_f < 1) next_f = 1;
        if (next_f > 12) next_f = 12;
        st.fan_speed = static_cast<uint8_t>(next_f);
        return true;
    }
    if (action == "fan" && has_value) {
        int target = value < 1 ? 1 : (value > 12 ? 12 : value);
        st.fan_speed = static_cast<uint8_t>(target);
        return true;
    }
    if (action == "drum_up" || action == "drum_down") {
        int next_d = static_cast<int>(st.drum_speed) + ((action == "drum_up") ? 1 : -1);
        if (next_d < 1) next_d = 1;
        if (next_d > 9) next_d = 9;
        st.drum_speed = static_cast<uint8_t>(next_d);
        return true;
    }
    if (action == "drum" && has_value) {
        int target = value < 1 ? 1 : (value > 9 ? 9 : value);
        st.drum_speed = static_cast<uint8_t>(target);
        return true;
    }
    if (action == "preheat" && has_value) {
        return true;
    }
    return false;
}

/**
 * @brief Serializes BulletState into the JSON schema expected by the
 *        BulletSpy web dashboard (/ws and /api/state).
 */
inline std::string state_to_json(const BulletState& st) {
    char buf[3072];
    auto num = [](float v, char* out, size_t n) {
        if (std::isnan(v)) std::snprintf(out, n, "null");
        else               std::snprintf(out, n, "%.1f", v);
    };
    char pbt[12], pet[12];
    num(st.probe_bt_c, pbt, sizeof(pbt));
    num(st.probe_et_c, pet, sizeof(pet));
    std::snprintf(
        buf, sizeof(buf),
        "{"
        "\"timestamp\":%.3f,"
        "\"mode\":\"%s\","
        "\"model\":\"%s\","
        "\"protocol\":%u,"
        "\"allow_write\":%s,"
        "\"code_required\":true,"
        "\"usb_mode_pref\":\"%s\","
        "\"usb_status\":\"%s\","
        "\"cycle_id\":%u,"
        "\"cycle\":\"%s\","
        "\"roast_clock\":\"%s\","
        "\"minutes\":%u,"
        "\"seconds\":%u,"
        "\"drum_temp_ibts_c\":%.1f,"
        "\"drum_ror_c_min\":%.1f,"
        "\"bean_temp_c\":%.1f,"
        "\"bean_ror_c_min\":%.1f,"
        "\"exhaust_temp_c\":%.1f,"
        "\"inlet_temp_c\":%.1f,"
        "\"hot_air_temp_c\":%.1f,"
        "\"ibts_ambient_c\":%.1f,"
        "\"heater_power\":%u,"
        "\"fan_speed\":%u,"
        "\"drum_speed\":%u,"
        "\"fan_rpm\":%u,"
        "\"drum_rpm\":%u,"
        "\"ibts_fan_rpm\":%u,"
        "\"induction_fan_rpm\":%u,"
        "\"voltage_v\":%.1f,"
        "\"current_a\":%.2f,"
        "\"active_power_w\":%.1f,"
        "\"power_setpoint_w\":%u,"
        "\"line_freq_hz\":%.2f,"
        "\"igbt_temp1_c\":%.1f,"
        "\"igbt_temp2_c\":%.1f,"
        "\"energy_used_wh\":%.1f,"
        "\"diff_pressure_pa\":%.2f,"
        "\"pressure_hpa\":%.1f,"
        "\"humidity_pct\":%.1f,"
        "\"crack_count\":%u,"
        "\"error_counts\":%u,"
        "\"room_temp_c\":%.1f,"
        "\"room_humidity_pct\":%.1f,"
        "\"battery_v\":%.2f,"
        "\"battery_pct\":%u,"
        "\"probe_bt_c\":%s,\"probe_et_c\":%s,"
        "\"target_drop_c\":%.1f,"
        "\"eta_drop_seconds\":%d,"
        "\"eta_drop_str\":\"%s\","
        "\"roast_stage\":\"%s\","
        "\"roast_stage_short\":\"%s\","
        "\"roast_stage_desc\":\"%s\","
        "\"roast_stage_color\":\"%s\","
        "\"roast_progress_pct\":%.1f,"
        "\"raw_pkt1_hex\":\"%s\","
        "\"raw_pkt2_hex\":\"%s\","
        "\"raw_frames\":{\"a0_temp\":\"%s\",\"a1_fan\":\"%s\",\"a2_power\":\"%s\"}"
        "}",
        st.timestamp_sec,
        st.mode,
        st.model,
        st.protocol,
        st.allow_write ? "true" : "false",
        st.usb_mode_pref,
        st.usb_status,
        st.cycle_id,
        st.cycle,
        st.roast_clock,
        st.minutes,
        st.seconds,
        st.drum_temp_ibts_c,
        st.drum_ror_c_min,
        st.bean_temp_c,
        st.bean_ror_c_min,
        st.exhaust_temp_c,
        st.inlet_temp_c,
        st.hot_air_temp_c,
        st.ibts_ambient_c,
        st.heater_power,
        st.fan_speed,
        st.drum_speed,
        st.fan_rpm,
        st.drum_rpm,
        st.ibts_fan_rpm,
        st.induction_fan_rpm,
        st.voltage_v,
        st.current_a,
        st.active_power_w,
        st.power_setpoint_w,
        st.line_freq_hz,
        st.igbt_temp1_c,
        st.igbt_temp2_c,
        st.energy_used_wh,
        st.diff_pressure_pa,
        st.pressure_hpa,
        st.humidity_pct,
        st.crack_count,
        st.error_counts,
        st.room_temp_c,
        st.room_humidity_pct,
        st.battery_v,
        st.battery_pct,
        pbt, pet,
        st.target_drop_c,
        st.eta_drop_seconds,
        st.eta_drop_str,
        st.roast_stage,
        st.roast_stage_short,
        st.roast_stage_desc,
        st.roast_stage_color,
        st.roast_progress_pct,
        st.raw_pkt1_hex,
        st.raw_pkt2_hex,
        st.raw_a0_hex,
        st.raw_a1_hex,
        st.raw_a2_hex
    );
    return std::string(buf);
}

} // namespace bulletspy
