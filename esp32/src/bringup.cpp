// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Copyright (c) 2026 Beanzilla Coffee Worldwide LLC. All rights reserved.
// BeanzillaBoard accessory bring-up: LED, I2C scan, encoder, external output.
#include <Arduino.h>
#include <Wire.h>
#include "pins_beanzilla.h"
using namespace beanzilla;

void setup() {
    Serial.begin(115200);
    for (int p : {PIN_ENC_A, PIN_ENC_B, PIN_ENC_SW}) pinMode(p, INPUT);
    pinMode(PIN_EXT_OUT, OUTPUT);
    digitalWrite(PIN_EXT_OUT, LOW);
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
}

void loop() {
    static uint32_t last = 0;
    static int step = 0;
    if (millis() - last >= 1000) {
        last = millis();
        neopixelWrite(PIN_RGB_LED, step % 3 == 0 ? 32 : 0, step % 3 == 1 ? 32 : 0, step % 3 == 2 ? 32 : 0);
        ++step;
        Serial.print("I2C:");
        for (uint8_t a = 8; a < 120; ++a) {
            Wire.beginTransmission(a);
            if (Wire.endTransmission() == 0) Serial.printf(" 0x%02X", a);
        }
        Serial.printf("  ENC a=%d b=%d sw=%d\n", digitalRead(PIN_ENC_A), digitalRead(PIN_ENC_B), digitalRead(PIN_ENC_SW));
    }
    if (Serial.available()) {
        char c = Serial.read();
        if (c == '1') digitalWrite(PIN_EXT_OUT, HIGH);
        if (c == '0') digitalWrite(PIN_EXT_OUT, LOW);
    }
}
