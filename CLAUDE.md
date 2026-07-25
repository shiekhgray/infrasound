# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

A survey-grade, long-term (months–years) infrasound/low-frequency vibration
logger. A geophone (via ADS1256 ADC) and an ADXL355 accelerometer run in
parallel on the same vertical axis as an A/B comparison, feeding a pipeline
that ends in Prometheus/Grafana for trend visibility (2–40 Hz, particular
interest in 5–10 Hz). Full requirements, hardware wiring, pin mappings, and
design rationale live in `infrasound_prd.md` — read it before making
architectural changes; this file is a map, not a replacement for it.

## Architecture

Three components, each in its own directory, connected by two links:

```
[pico-firmware]  --USB serial, binary frames-->  [le-potato-service]  --rsync (not yet built)-->  [archive-machine]
```

- **`pico-firmware/`** (C, Pico SDK, runs on an RP2040): drives the ADS1256
  (SPI0, 100 SPS, DRDY-interrupt-timed) and ADXL355 (SPI1, 125 Hz ODR)
  independently, streams both as binary frames over USB CDC. No wall-clock,
  no filtering, no WiFi — deliberately narrow scope ("sample precisely,
  stream reliably").
- **`le-potato-service/`** (Python, runs on a Libre Computer Le Potato SBC):
  decodes the frame stream, reconstructs wall-clock timestamps, computes
  Welch PSD over a rolling window, and exposes Prometheus gauges. Local
  capture/buffer point only — not the permanent data store.
- **`archive-machine/`** (Docker Compose stack, runs on the archive box):
  Prometheus + Grafana + node-exporter, provisioned from disk (dashboards/alerts
  as code). Prometheus scrapes the Le Potato's exporter (pull, not push) via a
  `file_sd_configs` target file; Grafana renders the time-series/heatmap panels
  against it. See `archive-machine/README.md` for setup, network exposure, and
  the metric-name contract the dashboards/alerts are written against. The
  miniSEED archive tree and the Le Potato's rsync push into it are not yet
  built — the destination directory layout is documented but nothing writes to
  it yet.

**The wire protocol is the seam between the first two components and is
shared code, not just a shared spec**: `pico-firmware/src/frame.c`/`.h` and
`le-potato-service/frames.py` both implement the same 20-byte binary frame
(2-byte sync `0xAA 0x55`, 1-byte source tag, 4-byte per-channel counter,
3×int32 payload, CRC-8) independently in C and Python — see
`pico-firmware/README.md` "Binary frame format" for the exact layout and the
reasoning behind each design choice (fixed-size framing, CRC-8 vs a plain
checksum, the stream-start marker for detecting Pico resets). If you change
one side, you must change the other, and re-verify by hand (there's no
shared schema/codegen) — see "Testing wire-protocol changes" below.

### Le Potato service internals

`service.py` wires together, in order: `serial_reader.py` (opens the Pico's
tty raw, resyncs on CRC failure) → `wallclock.py` (anchors each channel's
monotonic counter to host wall-clock time, re-anchoring hourly to bound
Pico crystal drift, handling both stream-start resets and uint32 counter
wraparound) → `ring_buffer.py` (rolling 10s window per channel; only Z axis
of the accelerometer is buffered, X/Y are decoded but currently discarded)
→ `psd.py` (Welch PSD every 10s, `nperseg` deliberately set to the sample
rate so bins land exactly on integer Hz — see its docstring) → `exporter.py`
(Prometheus gauges `infrasound_band_rms` and `infrasound_psd_amplitude`).

PSD/band-RMS values are currently **raw ADC/accelerometer counts**, not
physical units (volts/velocity, g/acceleration) — an open, deliberately
deferred calibration decision, not an oversight (see `infrasound_prd.md`
open questions).

## Commands

### pico-firmware (build + flash)

```sh
# one-time setup
sudo apt install cmake gcc-arm-none-eabi libnewlib-arm-none-eabi build-essential
git clone -b master https://github.com/raspberrypi/pico-sdk.git ~/pico-sdk
cd ~/pico-sdk && git submodule update --init
export PICO_SDK_PATH=~/pico-sdk

cd pico-firmware
mkdir -p build && cd build
cmake ..
make -j$(nproc)          # produces build/infrasound_pico.uf2
```

Flash (Pico must be in BOOTSEL mode first — hold BOOTSEL, plug in/reset,
release):

```sh
cd pico-firmware
sudo ./flash.sh          # resolves the device via /dev/disk/by-label/RPI-RP2
```

No automated test suite for the firmware — verification is bench-testing
against real hardware (see `pico-firmware/README.md` "Bench test
checklist").

### le-potato-service

```sh
cd le-potato-service
python3 -m venv .venv    # needs `sudo apt install python3.13-venv` first
.venv/bin/pip install -r requirements.txt

.venv/bin/python service.py --port /dev/ttyACM0 --exporter-port 9110
curl localhost:9110/metrics | grep infrasound
```

Standalone frame-stream debugging (prints decoded frames as they arrive,
independent of the full service):

```sh
.venv/bin/python decode_frames.py /dev/ttyACM0
```

No automated test suite here either. **`scipy`/`numpy`/`prometheus_client`
import takes ~7 seconds on the Le Potato's ARM CPU** — a short `timeout`
during manual testing will look like a hang when it's actually still
importing; budget for it (startup + at least one full 10s PSD window).

### Testing wire-protocol changes

There's no hardware-in-the-loop CI. The pattern used so far, in increasing
order of fidelity:
1. Round-trip the C encoder against an independent Python re-implementation
   of the same algorithm (e.g. CRC-8) to catch encode/decode drift before
   touching hardware.
2. Feed synthetic frames through a `pty` (a fake serial device written to
   from a small script using `frames.py`'s functions) into
   `le-potato-service` to smoke-test the full pipeline without hardware —
   inject a known-frequency tone and confirm it lands in the expected
   Prometheus bin.
3. Flash real hardware and run `decode_frames.py` against it, checking for
   zero CRC failures and zero counter gaps over at least several hundred
   frames.

## Current status

Pico firmware and the Le Potato service's capture/PSD/Prometheus path are
built and verified against real hardware. `archive-machine/` is deployed and
live on the archive box (`foxbox`, 192.168.10.211): Prometheus is scraping
the Le Potato's exporter at its real LAN IP (mDNS via `lepotato.local` didn't
resolve reliably, so the target file uses the IP directly — see
`prometheus/targets/lepotato.json`), and both `infrasound_band_rms` and
`infrasound_psd_amplitude` are flowing into Grafana for both channels.
Grafana's admin password has been changed from the `changeme` default.
Currently running unattended to characterize the noise floor over a few
days — an initial look showed a shared ~19 Hz peak on both the geophone and
accelerometer (same source, both sensors agree — a good A/B sign), with the
5–10 Hz band of primary interest quiet by comparison.

Two gaps worth knowing about before reading too much into the alerts or
leaving this unattended for a while:
- `prometheus/alerts.yml`'s severity tiers (15m warning / 24h critical)
  assume the Le Potato buffers 14 days locally before pruning. That local
  buffer is the not-yet-built miniSEED/SDS writer (see below) — today
  `ring_buffer.py` only holds a 10s rolling window to feed the next PSD
  computation, so an outage does not currently have a 14-day grace period;
  raw data during any gap is simply lost, though the derived PSD/RMS metrics
  already scraped remain in Prometheus.
- CRC failures and counter gaps are logged by `serial_reader.py` but not
  exported as a metric, so a flaky USB/WiFi link on the Le Potato won't show
  up in Grafana — only in that service's logs.

A systemd unit to run `le-potato-service` unattended (rather than ad hoc) was
in progress as of the last check-in; confirm it's in place and not
restart-looping before trusting multi-day unattended runs.

Not yet built: the miniSEED/SDS writer and rsync push to the archive machine
(blocked on SSH key setup between the two machines — not something to
provision automatically). See `infrasound_prd.md`'s "Suggested build order"
section for the authoritative up-to-date checklist.
