#pragma once
/**
 * @file access_code.h
 * @brief Checks the 8-digit code shown on the screen before the network may change anything.
 *
 * SPDX-License-Identifier: PolyForm-Shield-1.0.0
 * Copyright (c) 2026 Beanzilla Coffee Worldwide LLC. All rights reserved.
 *
 * Wrong codes are limited to 5, then one more every 12 s, across all clients together. A correct
 * code does not reset the limit, so normal use never buys an attacker extra guesses.
 */

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace bulletspy {

enum class AccessResult : uint8_t { OK, MISSING, WRONG, LOCKED };

class AccessGuard {
public:
    static constexpr size_t   DIGITS      = 8;
    static constexpr uint8_t  MAX_TRIES   = 5;
    static constexpr uint32_t TRY_BACK_MS = 12000;

    static bool is_valid(const char* code) {
        if (!code || std::strlen(code) != DIGITS) return false;
        for (size_t i = 0; i < DIGITS; ++i) {
            if (code[i] < '0' || code[i] > '9') return false;
        }
        return true;
    }

    bool begin(const char* code) {
        code_[0] = '\0';
        if (!is_valid(code)) return false;
        std::memcpy(code_, code, DIGITS + 1);
        return true;
    }

    // Spaces and dashes in `given` are ignored, so "1234 5678" works as shown on the screen.
    AccessResult check(const char* given, uint32_t now_ms) {
        if (!given || !given[0]) return AccessResult::MISSING;
        refill(now_ms);
        if (tries_ == 0) return AccessResult::LOCKED;

        char   digits[DIGITS] = {0};
        size_t n  = 0;
        bool   ok = is_valid(code_);
        for (const char* p = given; *p; ++p) {
            if (*p == ' ' || *p == '-') continue;
            if (n == DIGITS) { ok = false; break; }
            digits[n++] = *p;
        }
        uint8_t diff = 0;
        for (size_t i = 0; i < DIGITS; ++i) diff |= static_cast<uint8_t>(digits[i] ^ code_[i]);
        if (ok && n == DIGITS && diff == 0) return AccessResult::OK;

        if (tries_ == MAX_TRIES) last_refill_ms_ = now_ms;
        --tries_;
        return AccessResult::WRONG;
    }

private:
    void refill(uint32_t now_ms) {
        while (tries_ < MAX_TRIES && (now_ms - last_refill_ms_) >= TRY_BACK_MS) {
            ++tries_;
            last_refill_ms_ += TRY_BACK_MS;
        }
    }

    char     code_[DIGITS + 1] = {0};
    uint8_t  tries_            = MAX_TRIES;
    uint32_t last_refill_ms_   = 0;
};

// "12345678" -> "1234 5678"
inline void format_access_code(const char* code, char* out, size_t out_len) {
    if (AccessGuard::is_valid(code)) std::snprintf(out, out_len, "%.4s %.4s", code, code + 4);
    else if (out_len) out[0] = '\0';
}

} // namespace bulletspy
