# Why BulletSpy shortens the USB reset

**Short version:** the Bullet R2 only connects to an ESP32-S3 if the USB port reset lasts about
3 ms. Espressif's driver uses 30 ms. `src/usb_short_reset.cpp` fixes that.

> 𒐈 ✔  𒌍 ✘ (3 good, 30 bad)

## Symptom
- BulletSpy stays on `NO ROASTER DETECTED`, status `USB_HOST_WAITING`.
- The same roaster works on a PC, where it shows up as `0483:a4cd`.
- The ESP-IDF driver logs `HUB: Root port reset failed`.

## Cause
After a reset of 10 ms or more, the R2 takes about 100 µs to raise `D+` again. The ESP32-S3 port
sees that gap as an unplug and never comes up. Why the R2 is slow is not known. One guess is that
its USB goes to sleep during a long reset.

Measured on a real R2, with a Waveshare RLCD-4.2 (2027-01-01, one run of each):

| Reset length | `D+` back after | Port stays up |
| :--- | ---: | :---: |
| **3 ms, full-speed mode** | **2 µs** | **yes** |
| 10 ms, full-speed mode | 92 µs | no |
| 30 ms, as the driver does it | 108 µs | no |
| 30 ms, full-speed mode | 110 µs | no |
| 30 ms twice, full-speed mode | 110 µs | no |
| 30 ms, board pull-downs off, full-speed mode | 103 µs | no |
| 30 ms, board holds `D+` up | 64 µs | no |
| 30 ms, board holds `D+` up, full-speed mode | 64 µs | no |
| 120 ms, full-speed mode | 112 µs | no |

Not the cause: a faulty board (two boards failed the same way), missing 5 V at the roaster, or the
ESP32's own Serial/JTAG pull-up.

## Fix
- The driver is precompiled in Arduino-ESP32 2.0.17 (ESP-IDF 4.4.7), so its timing can't be
  configured. We link with `-Wl,--wrap=vTaskDelay` and shorten only the driver's 30 ms reset wait.
- `usb_bullet_host.h` also skips the empty packet that appears to follow each R2 frame, and reads
  R2 frames as they arrive. It used to read four packets a second.

**Result:** 10 out of 10 reconnects on the Waveshare board with a real R2.

## Watch out
- 3 ms is shorter than the 10 ms in the USB 2.0 standard.
- Not tested yet with this fix: R1 roasters, the Freenove board, BeanzillaBoard, a full roast, or
  controlling the roaster.
- **After upgrading Arduino-ESP32 or ESP-IDF, test with a real roaster.** If the driver's reset wait
  is no longer exactly 30 ms, or no longer uses `vTaskDelay`, the fix silently stops working.

## Wiring
The Waveshare and Freenove boards can't send 5 V to the roaster. Tested setup: a powered USB-C OTG
adapter with no hub chip.

| Adapter port | Connect |
| :--- | :--- |
| `DEVICE` | Roaster (gets 5 V) |
| `PC` | Board (gets **no** power, so it needs a battery) |
| Power lead | USB charger |

USB hubs are not supported by this driver version.
