#!/usr/bin/env python3
"""Quick bring-up decoder for the Pico's binary frame stream (see
pico-firmware/README.md "Binary frame format"). Prints decoded frames as
they arrive. Not the real Le Potato service (see service.py for that) —
just enough to confirm the frame format round-trips correctly over real
hardware.
"""

import argparse
import sys

from frames import SOURCE_NAMES
from serial_reader import SerialReader


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("port", nargs="?", default="/dev/ttyACM0")
    ap.add_argument("-n", "--count", type=int, default=0,
                     help="stop after N good frames (0 = run until Ctrl-C)")
    args = ap.parse_args()

    reader = SerialReader(args.port)
    print(f"reading {args.port}, looking for sync aa 55 ...", file=sys.stderr)

    good = 0
    counters = {}
    try:
        for source, counter, values in reader.frames():
            name = SOURCE_NAMES.get(source, f"0x{source:02x}")
            gap = ""
            if source in counters and counter != counters[source] + 1:
                gap = f"  ** GAP (prev {counters[source]}) **"
            counters[source] = counter
            good += 1
            print(f"{name:12s} counter={counter:<10d} values={values}{gap}")
            if args.count and good >= args.count:
                break
    except KeyboardInterrupt:
        pass
    finally:
        reader.close()

    print(f"\n{good} good frames", file=sys.stderr)


if __name__ == "__main__":
    main()
