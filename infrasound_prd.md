# Infrasound / low-frequency logging system — PRD

## Goal

Survey-grade, long-term (months–years) ground-coupled infrasound and low-frequency
vibration logger, installed on a concrete garage slab. Purpose: detect and characterize
distant industrial infrasound sources (pipelines, data centers) over time. Not a
precision scientific instrument — "good enough to see trends and confirm/rule out
concerns," not lab-grade.

Two sensors run in parallel as an A/B comparison of transducer technologies on the
same physical axis (vertical):

- **Geophone** (4.5 Hz, 28.8 V/m/s, 375Ω coil) → ADS1256 24-bit ADC → captures ground
  velocity, mechanically rolls off below ~4.5 Hz
- **ADXL355** accelerometer (±2g range) → captures ground acceleration, flat DC–40+ Hz

Target frequency range: 2–40 Hz, with particular interest in the 5–10 Hz band.

## System architecture

Three pieces now, not two — the Le Potato is a local capture/buffer point, not the
final home for data or dashboards:

```
[Pico] --USB serial--> [Le Potato: local capture]  --rsync push (scheduled)--> [Big Linux machine: archive + Prometheus + Grafana]
  - drives ADS1256 via SPI    - reads framed samples over serial              - authoritative long-term miniSEED archive
  - drives ADXL355 via SPI    - writes rolling miniSEED files (SDS layout)    - Prometheus server (scrapes Le Potato's
  - DRDY-interrupt-timed      - retains a local rolling window only            exporter over the network — Le Potato is
    sampling                   (safety buffer against WiFi outages)            just a scrape target, runs no Prometheus
  - no wall-clock;            - pushes new/changed files to the archive        server itself)
    relative timestamps        machine via scheduled rsync                  - Grafana (time series + heatmap panels)
  - streams raw samples,      - prunes local files older than the retention
    framed                     window once rsync confirms they're synced
                             - maintains in-memory ring buffer, computes
                               Welch PSD every 10s, exposes Prometheus
                               gauges (band RMS + per-bin PSD) for the
                               archive machine to scrape
                             - assigns wall-clock timestamps (host time at
                               stream start + sample index × sample period)
```

Rationale for the split: the Le Potato sits in a dusty garage corner on an SD card —
not where years of irreplaceable seismic data should permanently live, and not a
machine anyone wants to be swapping storage on in place. It becomes a thin,
replaceable capture point; the big machine with real disks is the system of record.
Prometheus pulls (scrapes) rather than requiring the Le Potato to push metrics, so no
new code is needed on the Le Potato side for monitoring — only a target added to the
archive machine's Prometheus config.

Rationale for keeping SPI timing entirely on the Pico still applies unchanged: any SBC
that can read a USB serial port works, no SPI driver/overlay dependency.

## Part 1 — Pico firmware

**Platform:** Raspberry Pi Pico (RP2040), C/C++ with Pico SDK (or MicroPython if
preferred — flag tradeoff if so, hardware SPI throughput is fine either way at these
rates).

**Responsibilities:**

1. Drive ADS1256 (geophone channel):
   - SPI Mode 1 (CPOL=0, CPHA=1)
   - Internal oscillator (self-clocked, no external clock needed)
   - DRATE register set for 100 sps
   - PGA gain: start at 4x or 8x (empirically tune once hardware is bench-tested;
     make this a compile-time or runtime-configurable constant, not hardcoded)
   - Read triggered by DRDY pin going low (GPIO interrupt), not polled on a timer
2. Drive ADXL355 (accelerometer channel):
   - SPI, ODR set to 125 Hz (nearest supported step above the 100 sps target)
   - Read all three axes; only Z (vertical) is required for the core use case, but
     capture all three since they're free — decide whether X/Y are logged or discarded
3. Each device on its own SPI chip-select; independent read cadences (100 sps vs
   125 sps — do not force them to match)
4. Frame and stream samples over USB CDC serial to the host. Suggested frame format
   (adjust as needed, but define one explicitly): a fixed-size binary packet per
   sample containing: source tag (geophone/accel), monotonic sample counter, raw
   value(s). Avoid text/JSON framing at this rate — binary keeps it simple and fast.
5. No RTC on-device. Do not attempt wall-clock timestamping on the Pico — that's the
   SBC's job (see below). The Pico only needs a stable, monotonic sample clock.

**Explicit non-goals:** no on-device filtering/FFT, no WiFi, no local storage. Keep
this firmware narrowly scoped to "sample precisely, stream reliably."

## Part 2 — Le Potato service (Armbian, Python)

Local capture and short-term buffering only — not the permanent data store.

**Responsibilities:**

1. **Serial reader**: read framed packets from the Pico over USB serial, decode into
   per-channel sample streams.
2. **Wall-clock reconstruction**: record host wall-clock time at stream start; derive
   each sample's UTC timestamp from (start time + sample index × sample period).
   Periodically resync (e.g. hourly) against host time to correct for Pico crystal
   drift — define the resync strategy explicitly in implementation.
3. **Rolling miniSEED writer** (via ObsPy):
   - SDS directory layout: `/data/NETWORK/STATION/CHANNEL.TYPE/STATION.CHANNEL.TYPE.YEAR.DAYOFYEAR`
   - New file per day (per SDS convention) — no manual rotation
   - Network code: `XX` (informally reserved for unregistered/temporary use)
   - Station code: user's choice, e.g. `GARGE`
   - Geophone channel: `HHZ` or `SHZ` depending on final sample-rate-band letter
     convention (confirm against SEED channel naming table at 100 sps), location
     code `00`
   - Accelerometer channel: `HNZ` (N = accelerometer instrument code), location
     code `01`
   - Steim2 compression (ObsPy default) — no reason to use uncompressed
4. **Local retention window (buffer, not archive)**: keep only a rolling window of
   local miniSEED files (suggested default: 14 days — enough to ride out an extended
   WiFi/router outage without losing data, small enough not to stress the SD card).
   This is a safety buffer, not the system of record.
5. **Scheduled rsync push to the archive machine**: a systemd timer or cron job runs
   rsync-over-SSH (key-based auth, no password) on a regular cadence (suggested
   default: hourly) to push new/changed files under the SDS tree to a mirrored path
   on the big Linux machine.
6. **Prune-after-confirmed-sync**: only delete local files older than the retention
   window once rsync has confirmed they're present on the archive machine — never
   prune on a timer alone, to avoid data loss if the archive machine or network has
   been down.
7. **In-memory ring buffer**: last 10s of samples per channel, updated continuously
   from the serial reader. This is the *only* thing the PSD computation reads from —
   never re-read from disk for this purpose (adds I/O latency).
8. **Welch PSD computation**: every 10s (non-overlapping windows), compute PSD from
   the ring buffer via `scipy.signal.welch()` for each channel.
9. **Prometheus exporter** (`prometheus_client`), served locally on the Le Potato:
   - Band RMS gauges: integrate PSD over fixed bands (suggested: 2–5, 5–10, 10–20,
     20–40 Hz) — one gauge per band per channel
   - Per-bin PSD gauge: one metric (e.g. `infrasound_psd_amplitude`) with a
     `freq_hz` label taking integer values 2–40, plus a `channel` label
     (geophone/accelerometer) — update all label values every 10s window
   - This is a **scrape target only** — no Prometheus server runs on the Le Potato;
     the archive machine's Prometheus instance scrapes this endpoint over the network

## Part 3 — Archive machine (big Linux box, real disks)

The permanent home for both the raw data and the monitoring stack.

**Responsibilities:**

1. **rsync destination**: a mirrored SDS directory tree that receives pushes from the
   Le Potato — this becomes the authoritative, permanently-retained miniSEED archive.
   No retention pruning here (unlike the Le Potato's rolling buffer) — this is the
   long-term record.
2. **Prometheus server**: configured with the Le Potato's exporter endpoint as a
   scrape target (standard `scrape_configs` entry with the Le Potato's local network
   IP/hostname and exporter port — no code required, just config). Retention should
   be raised well beyond the 15-day default, since long-term trend visibility across
   years is the whole point of this project.
3. **Grafana**, pointed at this Prometheus instance:
   - Time series panel: band RMS gauges over time
   - Heatmap panel: per-bin PSD gauges (`freq_hz` as Y axis) — confirm this maps
     cleanly onto Grafana's heatmap panel query format during implementation
   - Since ObsPy/Python has direct filesystem access to the archive tree, deeper
     spectral analysis (beyond what Grafana shows) happens here too, reading
     directly from the mirrored SDS tree via `obspy.clients.filesystem.sds`

## Pin mapping and wiring reference

Decided during bring-up planning; Claude Code should treat these as fixed unless
bench testing reveals a problem.

### ADS1256 breakout (generic "MOD-ADS1256" board, mystery seller)

Identified onboard ICs, for reference: TI ADS1256 (main ADC), TI/Burr-Brown OPA350
(reference buffer op-amp, per TI's own recommended reference buffer circuit), ADR03
(2.5V precision voltage reference, feeds VREFP via the OPA350), AMS1117-3.3
(regulates the board's 5V input down to 3.3V for digital logic/SPI I/O). This is a
known/common design — SPI lines should already be 3.3V logic level even though the
board is powered from 5V, so no level shifter is needed to the Pico. **Confirm with a
multimeter on DRDY or CS before final assembly** (probe should read ~3.3V idle, not
5V) — this is a mystery-seller board, so verify rather than assume.

Power: board takes 5V in. Source this from the Pico's **VBUS** pin (raw USB 5V
passthrough) — this is safe here specifically because the board's own onboard
regulation (AMS1117 for digital, ADR03+OPA350 for the analog reference) isolates the
measurement from any ripple/noise on the raw 5V rail. No external clean 5V supply
needed.

**PDWN pin: tie to the board's 3.3V rail, NOT 5V.** PDWN is a digital control input
referenced to the digital supply (3.3V per the AMS1117), not the analog 5V rail —
driving it to 5V risks exceeding its absolute max rating. Tie it to the AMS1117's
3.3V output (or the Pico's 3.3V pin — same net once connected).

SPI pin mapping (Pico SPI0, dedicated to this device):

| ADS1256 pin | Function | Pico pin |
|---|---|---|
| SCLK | Clock | GP18 (SPI0 SCK) |
| DIN | Data into ADC | GP19 (SPI0 MOSI/TX) |
| DOUT | Data out of ADC | GP16 (SPI0 MISO/RX) |
| CS | Chip select | GP17 (SPI0 CSn) — drive manually in firmware, not
via SPI peripheral auto-CS, since ADS1256 sometimes needs CS held low across
multiple back-to-back commands |
| DRDY | Data-ready interrupt | GP20 (GPIO interrupt input) |
| PDWN | Power-down control | tied directly to 3.3V rail, not a Pico GPIO |

**Geophone wiring to the ADS1256's AIN0–7 header:** the geophone is a true floating
differential source (like a dynamic mic/speaker-in-reverse, not a guitar pickup —
small bipolar AC voltage, no ground reference). Wire both geophone leads to two AIN
pins (e.g. AIN0 and AIN1), and configure the ADS1256's MUX register for a differential
read: AIN0 as AINP, AIN1 as AINN. Do not use the adjacent GND row for this channel —
that row is for single-ended sensors, which the geophone is not. Use a twisted pair
(shielded if the run is more than a few inches) from geophone to carrier PCB given the
millivolt-scale signal.

**Input protection (required, carrier PCB):** the geophone's 28.8 V/(m/s) sensitivity
means mishandling (picking it up abruptly, a drop, hitting its internal mechanical
end-stop) can produce a transient of many volts — well outside the ADS1256's safe
input window (AGND − 100mV to AVDD + 100mV per datasheet). Add, on the carrier PCB,
in series with each geophone lead before AIN0/AIN1:
- A series resistor (1–4.7kΩ) on each lead — negligible effect on the mV-scale signal
  given the ADS1256's high input impedance with buffer enabled, but limits fault
  current into the ADC during a transient
- A dual Schottky diode clamp (e.g. BAT54S) from each AIN pin to AVDD and AGND, at
  the ADC input — gives transients a fast, controlled path to the rails instead of
  relying on the ADS1256's own internal ESD diodes as the primary protection

### ADXL355 breakout (EVAL-ADXL355Z)

Reference: [EVAL-ADXL354/EVAL-ADXL355 User Guide (UG-1030)](https://www.analog.com/media/en/technical-documentation/user-guides/EVAL-ADXL354-355-UG-1030.pdf),
pinout diagrams on p.3.

Power: VDD and VDDIO both tied to the Pico's **3.3V rail** (not 5V — VSUPPLY absolute
max is 3.6V). Tie both to the same 3.3V source to satisfy the datasheet's "VSUPPLY
must not exceed VDDIO by more than 0.5V" requirement without needing power-sequencing
circuitry.

V1P8ANA and V1P8DIG (header P2) are **outputs** of the chip's internal 1.8V LDO
regulators — do not connect these to anything; the eval board's own decoupling
capacitors handle them.

**STBY pin (header P2, physically a 3-pin jumper on the eval board):** grounding STBY
puts the chip in standby; tying it high (to VDDIO) enables measurement mode. The
board ships jumpered to VDDIO by default — **leave the stock jumper in place**, this
is already the correct "always measuring" configuration for this project. No Pico
connection needed for this pin.

INT1/INT2: not used (this project reads raw samples via DRDY-driven polling, not
FIFO/activity-interrupt features) — leave unconnected.

SPI pin mapping (Pico SPI1, dedicated to this device, kept electrically separate from
the ADS1256's SPI0):

| ADXL355 pin | Function | Pico pin |
|---|---|---|
| SCLK/VSSIO | Clock | GP10 (SPI1 SCK) |
| MOSI/SDA | Data to accelerometer | GP11 (SPI1 MOSI/TX) |
| MISO/ASEL | Data from accelerometer | GP12 (SPI1 MISO/RX) |
| CS/SCL | Chip select | GP13 (SPI1 CSn) — must be actively driven, not
floating/tied, so the chip stays locked in SPI mode rather than falling back to I2C |
| DRDY | Data-ready interrupt | GP14 (GPIO interrupt input) |

**Why two separate SPI peripherals instead of one shared bus:** the ADS1256 and
ADXL355 sample at different, unsynchronized rates (100 sps vs 125 Hz) with
independent DRDY signals. Separate SPI0/SPI1 peripherals mean one device's
transaction can never block or interfere with the other's — no bus arbitration logic
needed in firmware. Do **not** tie the two devices' DRDY lines together under any
circumstances — both are push-pull outputs, and shorting two actively-driven outputs
together risks damaging one or both chips whenever their DRDY states disagree (which
will happen constantly, given the differing sample rates).

## Hardware reference

| Component | Detail |
|---|---|
| Geophone | 4.5 Hz vertical, 28.8 V/m/s, 375Ω coil |
| ADC | ADS1256, 24-bit, SPI, DRDY-interrupt-driven, 100 sps, self-clocked |
| Accelerometer | ADXL355, ±2g range, SPI, 125 Hz ODR |
| MCU | Raspberry Pi Pico (RP2040) |
| SBC | Libre Computer Le Potato (AML-S905X-CC), running Armbian |
| WiFi | USB adapter, MediaTek MT7921AU chipset (in-kernel `mt76` driver, no DKMS)
— Le Potato has no onboard WiFi |
| Power backup | Waveshare UPS HAT (E), 4× 21700 cells (target: genuine 5000mAh+
cells from a reputable specialty vendor, not generic marketplace listings), sized for
~12h runtime at an estimated 4–6W system draw |
| Carrier | Custom FR4 PCB, ADS1256/ADXL355 eval boards as plug-in modules, screw
terminals for geophone leads, geophone input protection (series R + diode clamp, see
wiring section) |
| Enclosure | PLA (stiffness prioritized over ABS/ASA; garage temps in NC not a
concern); dry-mounted sensors only, no potting; gasketed seams for dust/spider
sealing; bulkhead RP-SMA (or scratch-built aluminum) passthrough for external WiFi
antenna |
| Install location | Concrete garage slab corner; geophone and accelerometer Z axes
physically co-aligned vertical |

## Suggested build order (for Claude Code plan mode)

1. ~~Pico firmware: bring up ADS1256 alone~~ — **done**, bench-tested on real
   hardware. See `pico-firmware/README.md`.
2. ~~Pico firmware: add ADXL355~~ — **done**, both streams interleave correctly.
   Binary frame format (sync + CRC-8 + stream-start marker) also done, replacing
   the original bring-up text protocol — see `pico-firmware/README.md` "Binary
   frame format".
3. ~~Le Potato: serial reader + wall-clock reconstruction~~ — **done**.
   `le-potato-service/serial_reader.py` (verified against real Pico hardware:
   1700+ frames, 0 CRC failures, 0 counter gaps) and `wallclock.py` (hourly
   resync, handles Pico reset via stream-start marker and uint32 counter
   wraparound). See `le-potato-service/README.md`.
4. Le Potato: miniSEED/SDS writer, verified by round-tripping a short capture through
   ObsPy's reader — **not started**. Wall-clock timestamps are already computed
   by step 3's code but currently unused past that point; this is what would
   consume them.
5. ~~Le Potato: ring buffer + Welch PSD~~ — **done**. `ring_buffer.py` + `psd.py`.
   Sanity-checked against a synthetic Pico with known injected tones (7 Hz
   geophone, 3 Hz accel) — both showed up as isolated peaks in the correct
   frequency bin, orders of magnitude above the noise floor elsewhere.
6. ~~Le Potato: Prometheus exporter~~ — **done**. `exporter.py` + `service.py`,
   verified via `curl localhost:9110/metrics` against both the synthetic test
   and real Pico hardware.
7. Le Potato → archive machine: rsync push script/timer + retention/pruning logic,
   tested by killing the network mid-transfer and confirming no data loss and no
   premature pruning — **not started**. Blocked on SSH key setup between the two
   machines (see open questions below).
8. ~~Archive machine: Prometheus scrape config pointed at the Le Potato, Grafana
   panels (time series, then heatmap)~~ — **done**, deployed and live on the
   archive box (`foxbox`, 192.168.10.211). See `archive-machine/README.md`.
   Running unattended for a few days to characterize the noise floor; an
   initial look showed both channels agreeing on a shared ~19 Hz peak (likely
   a nearby mechanical source, not infrasound), with the 5–10 Hz band of
   primary interest quiet by comparison. Two things this step surfaced that
   aren't built yet: `prometheus/alerts.yml`'s severity tiers assume the
   14-day local buffer from step 7 below, which doesn't exist, so an outage
   today loses raw data immediately rather than after 14 days; and CRC/counter
   gaps from `serial_reader.py` aren't exported as a metric, so a flaky
   Le Potato USB/WiFi link won't show up in Grafana, only in its logs.

## Open questions to confirm before/during implementation

- ~~PGA gain for the ADS1256~~ — bench-tested with the geophone attached: set to
  64x (max) for the lower noise floor, trading off headroom before clipping.
  See `pico-firmware/README.md` "Known limitations" for the tap-test numbers.
  Revisit if real operation shows clipping on strong events.
- Exact SEED channel-band letter for 100 sps (H vs S band) — worth a quick lookup
  against the current SEED convention table
- Whether X/Y axes of the ADXL355 are logged or discarded
- ~~Pico↔SBC serial packet format~~ — resolved: fixed-size 20-byte binary frame
  (2-byte sync, source tag, 4-byte per-channel counter, 3×int32 payload, CRC-8).
  See `pico-firmware/README.md` "Binary frame format" for the full layout and
  rationale.
- ~~Prometheus scrape interval vs. the 10s PSD window~~ — resolved: 15s scrape
  against the 10s PSD window, deliberately not a divisor of it so scrapes drift
  across the update boundary instead of aliasing onto it (a torn read then
  corrupts at most one sample). See `archive-machine/README.md` "Scrape
  interval vs. the 10s PSD window" for the full rationale and the better
  long-term fix (double-buffer the exporter's gauge set).
- Local retention window on the Le Potato (default suggested: 14 days) and rsync
  cadence (default suggested: hourly) — confirm these defaults fit, adjust if the
  network link is flakier than expected. Not built yet — today there is no local
  retention beyond the 10s PSD ring buffer, so this is not just a tuning
  question but a real gap until step 7 above is built.
- SSH key setup between Le Potato and the archive machine — needs to exist before the
  rsync step can be built/tested; not something Claude Code can provision on its own
- `lepotato.local` (mDNS) does not reliably resolve from the archive machine —
  neither the host nor the Prometheus container could resolve it, for reasons
  not fully diagnosed (avahi-daemon is running, nss-mdns is installed). Worked
  around by pointing `prometheus/targets/lepotato.json` at the Le Potato's
  static-ish LAN IP directly. Revisit if the Le Potato's IP ever changes via
  DHCP — there's no reservation for it currently.
- Physical units for the PSD/band-RMS gauges — currently raw ADC/accelerometer
  counts (`le-potato-service/psd.py`), not volts/velocity or g/acceleration.
  Converting requires picking and verifying conversion factors (geophone's
  28.8 V/(m/s) sensitivity combined with the ADS1256's 64x PGA gain and 2.5V
  reference; the ADXL355's 3.9ug/LSB at ±2g) — a calibration decision, not a
  plumbing change. Trends/relative comparisons work fine on raw counts in the
  meantime; absolute physical values won't be meaningful until this is
  addressed.
