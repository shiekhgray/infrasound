#!/usr/bin/env python3
"""Le Potato capture service — PRD build order steps 3, 5, 6: serial reader
+ wall-clock reconstruction, ring buffer + Welch PSD, Prometheus exporter.

Does NOT yet do: miniSEED/SDS writing (step 4), rsync push to the archive
machine (step 7). Those read from the same decoded frame stream but are
independent of the metrics path below, and are follow-on work.
"""

import argparse
import logging
import time

from exporter import Exporter
from frames import (
    ACCEL_SAMPLE_RATE_HZ,
    GEOPHONE_SAMPLE_RATE_HZ,
    SOURCE_ACCEL,
    SOURCE_GEOPHONE,
    SOURCE_STREAM_START,
)
from psd import BANDS_HZ, band_rms, compute_psd, psd_at_integer_bins
from ring_buffer import RingBuffer
from serial_reader import SerialReader
from wallclock import WallClock

PSD_WINDOW_S = 10.0

# source -> (exporter channel label, sample rate Hz)
CHANNELS = {
    SOURCE_GEOPHONE: ("geophone", GEOPHONE_SAMPLE_RATE_HZ),
    SOURCE_ACCEL: ("accelerometer", ACCEL_SAMPLE_RATE_HZ),
}

log = logging.getLogger("infrasound.service")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--port", default="/dev/ttyACM0", help="Pico USB CDC serial device")
    ap.add_argument("--exporter-port", type=int, default=9110,
                     help="local HTTP port Prometheus scrapes (default 9110)")
    args = ap.parse_args()

    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(name)s: %(message)s")

    wallclock = WallClock({src: 1.0 / rate for src, (_, rate) in CHANNELS.items()})
    buffers = {src: RingBuffer(int(rate * PSD_WINDOW_S)) for src, (_, rate) in CHANNELS.items()}
    exporter = Exporter(args.exporter_port)
    log.info("Prometheus exporter listening on :%d/metrics", args.exporter_port)

    reader = SerialReader(args.port)
    log.info("reading frames from %s", args.port)

    last_psd_at = time.monotonic()
    try:
        for source, counter, values in reader.frames():
            if source == SOURCE_STREAM_START:
                log.warning("Pico stream-start marker received - re-anchoring wall clock")
                wallclock.on_stream_start()
                continue

            if source not in CHANNELS:
                continue

            wallclock.timestamp_for(source, counter)  # reserved for the future miniSEED writer

            # Geophone: single differential value. Accel: only Z (index 2)
            # feeds PSD/export for now — see frames.py's module docstring
            # and the PRD's still-open "X/Y logged or discarded" question;
            # X/Y are on the wire but unused until the miniSEED writer
            # exists to do something with all three axes.
            value = values[0] if source == SOURCE_GEOPHONE else values[2]
            buffers[source].append(value)

            now = time.monotonic()
            if now - last_psd_at >= PSD_WINDOW_S:
                last_psd_at = now
                for src, (channel_name, rate) in CHANNELS.items():
                    samples = buffers[src].snapshot()
                    if len(samples) < rate:  # need at least ~1s of data for a meaningful window
                        continue
                    freqs, psd = compute_psd(samples, rate)
                    bands = {f"{lo}_{hi}hz": band_rms(freqs, psd, (lo, hi)) for lo, hi in BANDS_HZ}
                    bins = psd_at_integer_bins(freqs, psd)
                    exporter.update(channel_name, bands, bins)
                log.info("updated PSD/band gauges")
    except KeyboardInterrupt:
        pass
    finally:
        reader.close()


if __name__ == "__main__":
    main()
