#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "../include/max31856.h"

struct FakeBus {
    uint8_t regs[16] = {0};
    void transfer(uint8_t* buf, size_t n) {
        uint8_t addr = buf[0] & 0x7F;
        bool write = buf[0] & 0x80;
        for (size_t i = 1; i < n; ++i) {
            if (write) regs[addr + i - 1] = buf[i];
            else       buf[i] = regs[addr + i - 1];
        }
    }
    void set_temp(uint8_t a, uint8_t b, uint8_t c) { regs[0x0C] = a; regs[0x0D] = b; regs[0x0E] = c; }
};

int main() {
    using bulletspy::Max31856;
    FakeBus bus;
    Max31856<FakeBus> tc(bus);
    assert(tc.begin());
    assert(bus.regs[0] == 0x90);   // auto convert, open-circuit detect on, 60 Hz
    assert(bus.regs[1] == 0x03);   // K type

    bus.set_temp(0x64, 0x00, 0x00); assert(tc.read_c() == 1600.0f);
    bus.set_temp(0x01, 0x90, 0x00); assert(tc.read_c() == 25.0f);
    bus.set_temp(0x00, 0x01, 0x00); assert(tc.read_c() == 0.0625f);
    bus.set_temp(0xFF, 0xFC, 0x00); assert(tc.read_c() == -0.25f);
    bus.set_temp(0xF0, 0x60, 0x00); assert(tc.read_c() == -250.0f);

    bus.regs[0x0F] = 0x01;          // open circuit
    assert(std::isnan(tc.read_c()));

    struct DeadBus { void transfer(uint8_t* b, size_t n) { std::memset(b, 0xFF, n); } } dead;
    Max31856<DeadBus> absent(dead);
    assert(!absent.begin());        // unfitted chip
    assert(std::isnan(absent.read_c()));
    std::puts("[PASS] max31856");
}
