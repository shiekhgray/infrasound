"""Per-channel rolling sample window. Per infrasound_prd.md item 7 — the
only thing PSD computation reads from; never re-read from disk for this
(adds I/O latency the 10s cadence doesn't need to pay)."""

from collections import deque

import numpy as np


class RingBuffer:
    def __init__(self, maxlen: int):
        self._buf = deque(maxlen=maxlen)

    def append(self, value):
        self._buf.append(value)

    def snapshot(self) -> np.ndarray:
        return np.array(self._buf, dtype=np.float64)

    def __len__(self):
        return len(self._buf)
