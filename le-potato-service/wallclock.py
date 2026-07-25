"""Wall-clock reconstruction for the Pico's sample streams. Per
infrasound_prd.md "Wall-clock reconstruction": the Pico has no RTC and only
sends a monotonic per-channel counter, so the host derives each sample's UTC
timestamp from (anchor wall-clock time + sample offset x sample period).
"""

import time


class WallClock:
    # PRD default suggestion: resync hourly against host time to correct
    # for Pico crystal drift.
    RESYNC_INTERVAL_S = 3600.0

    def __init__(self, sample_periods_s: dict):
        """sample_periods_s: {source: seconds_per_sample}"""
        self._sample_periods = sample_periods_s
        self._anchor_time = {}     # source -> wall-clock time.time() at anchor
        self._anchor_counter = {}  # source -> counter value at anchor

    def on_stream_start(self):
        """Call when a stream-start frame arrives (Pico boot/reset) — all
        prior anchors are invalid since counters have restarted at 0."""
        self._anchor_time.clear()
        self._anchor_counter.clear()

    def timestamp_for(self, source: int, counter: int) -> float:
        """Returns a UTC unix timestamp for this sample. Re-anchors (rather
        than trusting the extrapolated slope indefinitely) the first time a
        channel is seen and every RESYNC_INTERVAL_S after — this bounds how
        far crystal drift can accumulate before being corrected, at the
        cost of a small timestamp discontinuity at each resync. Good enough
        for trend visibility, not intended as lab-grade timing.
        """
        now = time.time()
        anchor_time = self._anchor_time.get(source)

        if anchor_time is None or (now - anchor_time) >= self.RESYNC_INTERVAL_S:
            self._anchor_time[source] = now
            self._anchor_counter[source] = counter
            return now

        anchor_counter = self._anchor_counter[source]
        # Counter is a firmware-side uint32 that wraps after ~1.1-1.4 years
        # at these sample rates (see pico-firmware/src/main.c). Hourly
        # resync keeps the anchor-to-current gap small (well under 2^31
        # samples), so treating the raw difference as a wrapped 32-bit
        # signed delta correctly handles the wrap boundary without needing
        # to track wrap count explicitly.
        delta = (counter - anchor_counter) & 0xFFFFFFFF
        if delta > 0x80000000:
            delta -= 0x100000000

        period = self._sample_periods[source]
        return anchor_time + delta * period
