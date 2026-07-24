# Pico firmware — infrasound logger

Status: **steps 1 and 2 of the PRD build order done and bench-tested** — both
the ADS1256 (geophone channel) and ADXL355 (accelerometer channel) are
verified working on real hardware, streaming interleaved over USB CDC. The
geophone itself isn't connected to the ADS1256 yet — waiting on Schottky
diodes for the input protection clamp (PRD "Input protection" section)
before wiring millivolt-scale sensor leads to unprotected ADC inputs.

## What's here

- `src/ads1256.c` / `src/ads1256.h` — SPI0 driver: init/config, DRDY-interrupt
  flag, single differential read (AIN0/AIN1) at 100 SPS.
- `src/adxl355.c` / `src/adxl355.h` — SPI1 driver: init/config (±2g range,
  125 Hz ODR), DRDY-interrupt flag, burst read of all three axes (20-bit
  signed counts).
- `src/main.c` — polls both DRDY flags independently and prints `G,<count>,
  <raw>` / `A,<count>,<x>,<y>,<z>` lines over USB CDC as each fires. Still a
  bring-up sanity check, not the final binary frame format (PRD "Pico↔SBC
  serial packet format" open question) — see "Known limitations" below.

Pin mapping matches `infrasound_prd.md` exactly:
- ADS1256 (SPI0): SCK=GP18, MOSI=GP19, MISO=GP16, CS=GP17 (manual), DRDY=GP20.
  PGA gain defaults to 4x (`ADS1256_PGA_GAIN_CODE` in `ads1256.h`) — untuned,
  per the PRD's open question; change this constant once the geophone is
  attached and you can see real signal headroom.
- ADXL355 (SPI1): SCK=GP10, MOSI=GP11, MISO=GP12, CS=GP13 (manual), DRDY=GP14.

Both DRDY pins share one GPIO IRQ callback (an RP2040 SDK constraint — only
one callback can be registered across all GPIOs) — `main.c` owns the shared
registration and dispatches to each driver's handler; see the doc comment on
`ads1256_gpio_irq_handler` in `ads1256.h`.

## Build

```sh
# one-time setup
sudo apt install cmake gcc-arm-none-eabi libnewlib-arm-none-eabi build-essential
git clone -b master https://github.com/raspberrypi/pico-sdk.git ~/pico-sdk
cd ~/pico-sdk && git submodule update --init
export PICO_SDK_PATH=~/pico-sdk

# build
cd pico-firmware
mkdir build && cd build
cmake ..
make -j$(nproc)
```

Produces `build/infrasound_pico.uf2`. Flash by holding BOOTSEL while plugging
the Pico in (mounts as a USB mass-storage device), then copy the `.uf2` over.

## Bench test checklist

1. Flash, connect via USB, open the serial port (e.g. `screen /dev/ttyACM0
   115200` or any terminal — baud rate is irrelevant over CDC but most tools
   want a value).
2. Confirm `G,...` and `A,...` lines interleave without one stalling the
   other, and that both counters increment without gaps.
3. Confirm ADXL355 Z-axis counts sit near +1g (~262144 counts at the ±2g
   range) at rest, consistent with its axis mounted close to vertical.
4. Multimeter-check DRDY/CS/PDWN read ~3.3V, not 5V or floating, before
   trusting the board's onboard regulation (mystery-seller ADS1256 board).
5. Beep-test every SPI wire (SCLK/DIN/DOUT/CS/DRDY) individually against the
   Pico's pin table above — a wire landing on the wrong physical pin can
   still "work" for some transactions while breaking others in confusing
   ways (see "Known limitations" for what this actually looked like).
6. Once the input protection clamp is wired, connect the geophone and tap
   test — confirm raw counts move plausibly (full-scale ±2^23 for the
   ADS1256's 24-bit signed output).

## Known limitations / bring-up notes

- **Text-per-sample throughput is well under the configured 100/125 SPS.**
  `printf()` over USB CDC in this SDK is slow enough per call that the
  DRDY-triggered read loop can't keep up with a full 100Hz text stream —
  observed throughput during bring-up was closer to 17-18 samples/sec on the
  ADS1256 channel alone. This doesn't indicate a hardware or timing problem
  (DRDY, self-cal, and SPI are all confirmed correct); it's exactly why the
  PRD scopes a binary frame format as separate follow-up work rather than
  shipping text framing as the final protocol.
- **ADS1256 self-cal duration scales with DRATE.** A fixed short delay after
  `CMD_SELFCAL` isn't enough margin at 100 SPS (self-cal takes several
  conversion cycles, i.e. tens of ms at this rate, not the ~1ms it'd take at
  the chip's fast default rate). The driver now waits for DRDY to actually
  go low (with a timeout) instead of guessing a fixed delay.
- **DRDY and CS must land on genuinely separate pins.** During bring-up, a
  wiring mistake put the ADS1256's DRDY and CS on the same physical Pico
  pin. SPI transactions still worked (CS's own low pulse happened to also
  satisfy DRDY's momentary low state), which made this look like a dead
  chip rather than a wiring bug — every register read came back as 0x00
  because reads were attempted before self-cal actually finished, not
  because of the DRDY/CS collision itself, but the two issues compounded
  and made diagnosis slower. Worth beep-testing DRDY and CS as fully
  independent nets, not just "does this wire reach *a* Pico pin."
