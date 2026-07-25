# Pico firmware — infrasound logger

Status: **steps 1 and 2 of the PRD build order done and bench-tested** — both
the ADS1256 (geophone channel) and ADXL355 (accelerometer channel) are
verified working on real hardware, streaming interleaved over USB CDC. The
geophone is now wired in (input protection circuitry built, 220Ω series
damping resistor, both coil halves biased to 2.5V) and tap-tested — see
"Known limitations" below for the gain-tuning findings.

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
  PGA gain is set to 64x (`ADS1256_PGA_GAIN_CODE` in `ads1256.h`, max the
  ADS1256 supports) — see "Known limitations" below for why.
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
   ADS1256's 24-bit signed output). **Done** — see "Known limitations" below
   for the tap-test numbers and gain tuning that followed.

## Known limitations / bring-up notes

- **PGA gain tuned empirically at 64x (max) after tap-testing the real
  geophone; watch for clipping.** With the geophone wired in (protection
  circuitry, 220Ω series damping resistor, both coil halves biased to 2.5V,
  MUX set to AIN0−AIN1 differential), resting-noise and tap-test captures
  were compared at 4x and 64x gain (2.5V ADS1256 reference assumed):

  | | 4x (code 2) | 64x (code 6) |
  |---|---|---|
  | Full-scale (differential) | ±0.625V | ±39.06mV |
  | Resting noise (stddev) | ~97.5uV RMS | ~12.5uV RMS |
  | Observed tap peak | -2.16mV (0.35% of FS) | 25.4mV (65% of FS) |

  64x gives a meaningfully lower input-referred noise floor (not just
  quantization — the resolution increase revealed a real noise floor ~8x
  lower in absolute terms), which is what we want for a sensitive channel.
  The tradeoff is headroom: a solid tap already used 65% of full-scale at
  64x, vs 0.35% at 4x, for what was (as best we can tell from two
  uncontrolled taps) a comparably-sized knock. Decision: leave it at 64x for
  now and revisit if real operation shows clipping (raw counts pinned near
  +-8388608) on strong local events. 16x/32x (codes 4/5) are the fallback
  middle ground if 64x turns out too hot.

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
