# Geophone HAT — carrier PCB redesign notes

Planning notes for the next-generation carrier PCB (as of 2026-07-25, not yet
built). See `infrasound_prd.md` for the authoritative hardware spec (ADS1256/
ADXL355 pinout, geophone clamp component values, sensor wiring) — this file
covers what's new: folding the clamp circuit onto the carrier board, and
converting the carrier from a standalone board (linked to the Le Potato by a
USB cable) into a HAT that plugs directly into the Potato's 40-pin header.

## Goals

- Fold the (currently separate, bolt-on) geophone clamp circuit directly onto
  the carrier PCB instead of a second inline board.
- Increase density by eliminating the USB cable between the Pico and the Le
  Potato — carrier becomes a HAT on the Potato's 40-pin header.
- Do this without pogo pins and without redesigning down to a bare RP2040 —
  keep using an actual Pico module.

## Pico mounting

Solder the Pico module down by its castellated edge pads directly to the
carrier PCB, like a large SMD part — this is what those pads are designed
for (reflow-mountable), no socket or pogo pins needed.

## Replacing the USB link

The Pico's USB port is no longer used for data or power once solder-mounted
this way. Two links take its place, both routed through the 40-pin header:

### Data: UART, not USB CDC

- Pico UART0 TX (GP0) → Potato header pin 10 (RXD, GPIO15)
- Pico UART0 RX (GP1) → Potato header pin 8 (TXD, GPIO14)
- Both sides are 3.3V logic (Pico natively, and the Potato's header per its
  Pi-HAT-compatibility spec) — no level shifting needed.
- Still just a plain serial port on the Potato side (`/dev/serial0` instead
  of `/dev/ttyACM0`), so this doesn't violate the PRD's rationale for the
  link ("any SBC that can read a serial port works, no SPI driver/overlay
  dependency").

### Programming/debugging: SWD, not BOOTSEL

BOOTSEL's drag-and-drop UF2 flow requires USB mass-storage enumeration, so
it's not usable once the cable is gone. Instead, route the Pico's existing
(unpopulated on-module) 3-pin SWD debug header out to two spare Potato
GPIOs:

- Pico SWCLK → Potato header pin 18 (GPIO24)
- Pico SWDIO → Potato header pin 22 (GPIO25)
- Pico RUN (reset) → Potato header pin 16 (GPIO23) — lets the Potato assert
  reset in software; no physical button needed once this is sealed in an
  enclosure.

BOOTSEL itself does not need to be wired — SWD can halt the core and write
flash directly regardless of bootloader state.

**OpenOCD driver note:** the Le Potato is Amlogic S905X-based, not
Broadcom, so the `bcm2835gpio` interface driver (the common choice on actual
Raspberry Pi hardware) will not work here. Use `linuxgpiod` (or `sysfsgpio`)
instead — the header is physically/electrically Pi-compatible, so only the
OpenOCD `interface` config line differs, not the wiring above.

## Power

- Pico: powered from the Potato header's 5V (pin 2 or 4) into the Pico's
  own `VSYS` pin, which feeds its onboard regulator to produce 3.3V for the
  RP2040. Pico's `VBUS`/USB data pins are left floating (no USB host
  connected anymore).
- **Do not** power the Pico from the Potato header's pins 1/17. Those are
  3.3V *outputs* from the Potato's own onboard regulator (for small HAT
  peripherals like an ID EEPROM), not inputs — driving them externally
  fights the board's regulator, and their current budget is meant for
  trivial ICs, not a whole RP2040 + ADC + accelerometer. Likewise, don't tie
  the Pico's `3V3(OUT)` pin to header pins 1/17 — that would put two
  regulators on one rail.
- ADS1256 and ADXL355 power/regulation are unchanged from the existing
  carrier design — see `infrasound_prd.md`'s pin mapping section.

## Signal summary

Total new signals between the Potato header and the Pico (7 wires/traces):

| Signal | Header pin | Direction |
|---|---|---|
| 5V | 2 or 4 | Potato → Pico `VSYS` |
| GND | any of 6/9/14/20/25/30/34/39 | shared |
| UART TXD (GPIO14) | 8 | Potato → Pico RX (GP1) |
| UART RXD (GPIO15) | 10 | Pico TX (GP0) → Potato |
| SWCLK (GPIO24) | 18 | Potato ↔ Pico debug |
| SWDIO (GPIO25) | 22 | Potato ↔ Pico debug |
| RUN/reset (GPIO23) | 16 | Potato → Pico |

## Open items

- Not yet laid out in KiCad.
- Geophone clamp circuit values to carry over unchanged from the existing
  bolt-on board — see `infrasound_prd.md`'s "Input protection" note (series
  resistor + BAT54S dual Schottky clamp per lead).
- Confirm final choice of spare GPIOs against the Le Potato's actual pin
  reservations (avoid pins 27/28, reserved for HAT ID EEPROM, if HAT-spec
  compliance ever matters) before finalizing layout.
