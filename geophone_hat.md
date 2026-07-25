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

- Geophone clamp circuit, updated from schematic review (2026-07-25) —
  **implemented in schematic**:
  - Series resistors (R21–28): **4.7kΩ**, not 100k — depends on the ADS1256
    input buffer being enabled, which is a firmware change queued below.
    4.7k keeps clamp-diode leakage offset small and fault current ~1mA,
    with negligible noise/gain cost once BUFEN is on.
  - Clamp diodes: **BAT54S, SOT-23** (JLC basic part) — one dual-series
    package per input line (pin 2/K to +5V, pin 1/A to GND, pin 3/COM to
    signal), 8 parts total replacing 16 through-hole 1N4148s. Schottky Vf
    (~0.3V) conducts before the ADS1256's internal ESD diodes; silicon
    1N4148s (~0.7V) would not.
  - Topology is **clamp on the geophone side of the series R** (geo →
    clamped node → 4.7k → AIN). This deliberately deviates from the PRD's
    "clamp at the ADC input" note, and is the better arrangement here:
    clamp leakage lands on the ~375Ω coil node (~75µV offset) instead of
    across the 4.7k (~1mV), transients are caught at the connector before
    entering the board, the 4.7k then isolates the ADC pin from even the
    clamped node, and clamp current is inherently limited by the coil
    resistance (~27mA worst case vs the BAT54S's 200mA rating). Do not
    "fix" this back to the PRD arrangement.
- Damping resistor (R17–20): 330Ω is an unverified LLM suggestion, and the
  geophone is an unidentified Chinese unit with no datasheet — characterize
  it empirically before committing (see "Damping resistor" section below).
- Power — **implemented**: Pi 5V enters the Pico at **VSYS** (not VBUS)
  through D9 (SS14) in the VSYS branch only, so a USB debug cable and Pi
  power diode-OR cleanly at VSYS (D9 vs the Pico's onboard MBR120), while
  the analog rail (ADS1256/clamps/buffers) sees the Pi's full 5V — the
  ADS1256 board's ADR03 2.5V reference has a 4.5V minimum supply and can't
  afford a diode drop off a sagging Pi rail. Layout check: D9 anode faces
  the +5V rail, cathode (band) faces VSYS; a reversed D9 fails silently
  (Pico never powers from the Pi). Known quirk: powered over USB with the
  Pi off, the Pico + ADXL355 run but the ADS1256 is dark (it's on the Pi
  side of D9) — expected, not a fault.
- 2.5V bias: one shared RC-filtered divider (47k/47k + 10µF/10nF, ~0.7Hz
  corner) feeding all four buffer inputs — implemented.
- `v1p8ana`/`v1p8dig` marked as KiCad no-connects (done); same treatment
  for `int1`/`int2` unless deliberately reserved as named nets for future
  FIFO/interrupt use.
- Confirm final choice of spare GPIOs against the Le Potato's actual pin
  reservations (avoid pins 27/28, reserved for HAT ID EEPROM, if HAT-spec
  compliance ever matters) before finalizing layout.

## Firmware/service changes queued for when the HAT arrives

**Do not apply these while the hand-wired board is in service** — the
current firmware's assumptions match the current hardware. These are the
changes the HAT design requires, in rough order of necessity:

1. **Enable the ADS1256 input buffer (BUFEN).** `ads1256.c`'s init writes
   MUX/ADCON/DRATE but never STATUS, so BUFEN sits at its reset default:
   off. Buffer-off input impedance at PGA 64 is only a few kΩ — the HAT's
   4.7k series resistors would cause massive gain error against that. One
   register write in `ads1256_init()` (STATUS register 0x00, BUFEN is bit
   1). Two side effects to re-verify on the bench: buffered input range
   shrinks to AGND..AVDD−2V (0–3V at our 5V supply — the HAT's 2.5V bias
   sits inside it, but confirm), and tap-test amplitudes will shift
   slightly, so re-baseline against the "Known limitations" numbers in
   `pico-firmware/README.md`.

2. **Stream over UART0, not USB CDC.** `main.c` currently emits frames via
   `putchar_raw()` (USB stdio). Switch to direct `uart_write_blocking()` on
   uart0 (GP0/GP1) at **460800 baud** — worst case with 3 geophones + accel
   is ~8.5 kB/s against ~46 kB/s available at that rate. Prefer direct UART
   writes over stdio-over-UART to keep CR/LF translation out of the binary
   stream (same reasoning as the existing `putchar_raw` comment).
   Service side: `serial_reader.py` never sets a baud rate (USB CDC ignores
   it); it will need `termios` input/output speed set to match. The device
   on the Potato will not be `/dev/ttyACM0` — Amlogic header UARTs show up
   as `/dev/ttyAML*` (the `/dev/serial0` symlink is a Raspberry Pi
   convention and may not exist). Likely needs the uart-a device-tree
   overlay enabled via Libre Computer's `ldto` tool; verify the resulting
   device name, and confirm no serial console (getty/bootloader) is
   attached to that UART before trusting the link.

3. **SWD flashing via OpenOCD** replaces the BOOTSEL/UF2 flow and
   `flash.sh`. OpenOCD ≥ 0.12 (RP2040 support) on the Potato with the
   `linuxgpiod` interface driver (see "Programming/debugging" above for why
   not `bcm2835gpio`), pins per the signal table.

4. **Multi-geophone mux cycling** (only when the X/Y horizontals actually
   get populated — single-geophone v1 needs none of this). The ADS1256 is
   one ADC behind a mux, so N channels means cycling: on each DRDY, write
   MUX for the *next* channel, issue SYNC + WAKEUP, then RDATA the
   conversion that just completed. To keep ~100 SPS per channel with 3
   geophones, raise DRATE to 500 SPS (the ADS1256's filter settles in one
   conversion after SYNC, so cycled channels are fully settled — this is
   the datasheet-documented pattern). This obsoletes the simple
   DRDY-flag→read loop in `main.c`. Wire protocol grows new source tags
   (keep 0x01 = geo-Z; add e.g. 0x03/0x04 for geo-X/geo-Y) — that touches
   `frame.h`/`frame.c` and `frames.py` **in lockstep** (shared code, not
   shared spec — see CLAUDE.md), plus `service.py`'s CHANNELS map, ring
   buffers, and exporter channel labels. Link bandwidth is a non-issue on
   either USB or 460800-baud UART.

## Damping resistor: EG-4.5-II — leave DNP (or 12k for 0.7)

The element is identified from its can markings ("Geophone 4.5Hz / 375Ohm
Vertical / EG-4.5-II 28.8V/m/s / SM6V07838"): an **EGL EG-4.5-II**, a clone
of the Sensor/ION SM-6 (the serial prefix "SM6V" = SM-6-type, Vertical).
Published specs (egl-geo.com product page): natural frequency 4.5 Hz ±10%,
coil 375Ω ±5%, open-circuit sensitivity 28.8 V/m/s ±5%, **moving mass
11.3g**, **damping 0.6 ±5%** (no load condition stated — read as
open-circuit; modern 4.5 Hz exploration elements are internally damped to
~0.6 specifically so they need no external damping resistor, and 0.6 of
critical is the standard exploration damping).

The math with the real moving mass — shunt-added damping is
ζ_shunt = G²/(2·m·ω₀·(R_coil+R_shunt)) ≈ 1298/(375+Rs) for this element:

- **330Ω** (early LLM suggestion, never derived): adds ζ ≈ 1.84 on top of
  the native 0.6 → total ≈ 2.4, grossly overdamped, and divides the signal
  by 2.1×. **220Ω** (fitted, was on hand): total ≈ 2.8. Both wrong.
- **Target 0.7 total** needs only ζ ≈ 0.1 added → Rs ≈ 12.6k; use **12kΩ**
  (E24), which passes 97% of the signal.
- The HAT's bias network (2×100k to the 2.5V buffer) adds only ζ ≈ 0.006 —
  negligible, no correction needed.

**Decision: keep the damper footprints (R17–20) but populate nothing** —
run at the native 0.6, full signal, one less part. If bench data ever
argues for 0.7, populate 12k.

Verification tap test (do once, since this is a budget clone and the
spec's load condition is unstated): at ζ ≈ 0.6 a tap response shows a
single overshoot of ~10% of the initial peak and then dead; at 0.7, ~5%.
If the open-circuit tap test instead rings visibly for multiple swings,
the 0.6 spec is wrong — measure the first-overshoot ratio x = A_overshoot
/ A_peak, get ζ = −ln(x)/√(π² + ln²(x)), and resize Rs from the formula
above. Damping matters here because the 5–10 Hz band of primary interest
sits directly on the 4.5 Hz resonance — an underdamped peak colors exactly
those measurements.
