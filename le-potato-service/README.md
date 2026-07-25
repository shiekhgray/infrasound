# Le Potato service — infrasound logger

Status: **PRD build order steps 3, 5, 6 done and smoke-tested** — serial
reader + wall-clock reconstruction, ring buffer + Welch PSD, and the
Prometheus exporter are wired together and verified end-to-end against a
synthetic Pico (a fake serial device injecting known tones) and, for the
frame decode layer specifically, against real Pico hardware. Not yet done:
miniSEED/SDS writing (step 4) and rsync push to the archive machine (step
7) — see "What's not here yet" below.

## What's here

- `frames.py` — binary frame wire format (shared with `pico-firmware`'s
  `frame.c`): CRC-8, sync marker, parsing. Single source of truth so the
  decode side can't drift from the encode side.
- `serial_reader.py` — opens the Pico's USB CDC device in raw mode and
  yields decoded frames, resyncing on CRC failure.
- `wallclock.py` — reconstructs UTC timestamps from each channel's
  monotonic sample counter, anchored to host wall-clock time at first
  sample and re-anchored hourly to bound crystal-drift error. Handles the
  Pico's stream-start marker (re-anchor on reset) and uint32 counter
  wraparound.
- `ring_buffer.py` — fixed-size rolling window of the last 10s of samples
  per channel (geophone raw value; accelerometer Z only for now).
- `psd.py` — Welch PSD via `scipy.signal.welch`, band RMS (2-5/5-10/10-20/
  20-40 Hz), and per-integer-Hz PSD amplitude (2-40 Hz).
- `exporter.py` — Prometheus scrape target (`prometheus_client`), gauges
  `infrasound_band_rms{channel,band}` and
  `infrasound_psd_amplitude{channel,freq_hz}`.
- `service.py` — wires the above together: reads frames, updates the ring
  buffer, recomputes PSD/exports every 10s.
- `decode_frames.py` — standalone bring-up tool (prints decoded frames as
  they arrive); not part of the service, useful for debugging the Pico link
  directly.

## Setup

```sh
cd le-potato-service
python3 -m venv .venv          # needs `sudo apt install python3.13-venv` first
.venv/bin/pip install -r requirements.txt
```

## Running

```sh
.venv/bin/python service.py --port /dev/ttyACM0 --exporter-port 9110
```

Then confirm metrics are being served:

```sh
curl localhost:9110/metrics | grep infrasound
```

Add `le-potato-ip:9110` as a Prometheus scrape target on the archive
machine (PRD Part 3, item 2 — just a `scrape_configs` entry, no code).

## Known limitations / bring-up notes

- **scipy/numpy/prometheus_client import takes ~7 seconds on this
  hardware.** Measured via `time .venv/bin/python -c "import numpy,
  scipy.signal, prometheus_client"` on the Le Potato's ARM CPU. Not a bug —
  just means the process takes longer to become ready than you'd expect on
  a desktop. Worth setting a generous `TimeoutStartSec` if/when this is
  wrapped in a systemd unit, and worth remembering when bench-testing with
  a short timeout (a `timeout 10s` test run will look "stuck" when it's
  actually just still importing).
- **Smoke-tested against a synthetic Pico, not yet run for an extended
  period against the real one.** Verification so far: (1) `decode_frames.py`
  against real hardware — 1700+ frames, 0 CRC failures, 0 counter gaps,
  ~96% of nominal sample rate sustained over 16s (the ~4% gap is measurement
  overhead — Python startup + initial sync scan eating into the timed
  window — not dropped frames; see counter-gap evidence). (2) The full
  `service.py` pipeline against a fake serial device (a pty fed by a script
  that encodes real frames.py-format frames with known injected tones: 7 Hz
  on geophone, 3 Hz on accelerometer Z) — both tones showed up as sharp,
  isolated peaks in the correct `freq_hz` bin and correct band-RMS bucket,
  4-8 orders of magnitude above the noise floor in adjacent bins. Not yet
  run continuously against the real Pico for the sustained period that
  would catch, e.g., slow memory growth or serial reconnect handling.
- **Accelerometer X/Y are decoded but not fed to the ring buffer/PSD/
  exporter** — only Z (vertical) is used, per the PRD's "core use case."
  The PRD's "whether X/Y axes are logged or discarded" open question is
  still open; X/Y will matter once the miniSEED writer exists (it should
  probably log all three, since they're free on the wire) but there's no
  consumer for them yet.
- **Units are raw ADC/accelerometer counts, not physical units.** The PSD
  amplitude and band RMS gauges are in raw-count^2/Hz and raw-count RMS,
  not volts/velocity (geophone) or g/acceleration (accelerometer). Physical
  unit conversion is a deliberate deferral, not an oversight — it requires
  picking and verifying conversion factors (geophone's 28.8 V/(m/s)
  sensitivity combined with the ADS1256's 64x PGA gain and 2.5V reference;
  the ADXL355's 3.9ug/LSB at ±2g) against real calibrated behavior, which
  is a distinct decision worth its own discussion rather than a guess
  buried in this PSD-plumbing change. Trends/relative comparisons in
  Grafana will still work fine on raw counts; absolute physical values
  won't be meaningful until this is addressed.

## What's not here yet (PRD build order steps 4, 7)

- miniSEED/SDS writer (ObsPy) — the wall-clock timestamps `service.py`
  computes are currently unused past logging; they're what a miniSEED
  writer would consume.
- Local retention window + rsync push to the archive machine + prune-after-
  confirmed-sync. Needs SSH keys between the Le Potato and archive machine
  set up first (PRD open question — not something to provision
  automatically).
