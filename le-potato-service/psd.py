"""Welch PSD + band RMS, per infrasound_prd.md item 8 (Welch PSD every 10s)
and item 9 (band RMS gauges + per-bin PSD gauge with integer freq_hz 2-40).
"""

import numpy as np
from scipy.signal import welch

BANDS_HZ = [(2, 5), (5, 10), (10, 20), (20, 40)]
PSD_BIN_FREQS_HZ = list(range(2, 41))


def compute_psd(samples: np.ndarray, sample_rate_hz: float):
    """Welch PSD via scipy.signal.welch.

    nperseg is set to exactly the sample rate (in Hz), which makes Welch's
    frequency resolution (fs/nperseg) exactly 1 Hz — so bins land exactly on
    integer Hz values with no interpolation/nearest-neighbor lookup needed
    for the integer freq_hz gauge below. A 10s ring buffer at 100/125 sps
    gives ~19-20 overlapping 1s segments per window (scipy's default 50%
    overlap), which is enough averaging to be useful without the ring
    buffer needing to hold more than the PRD's specified 10s.
    """
    nperseg = min(len(samples), int(round(sample_rate_hz)))
    if nperseg < 2:
        return np.array([]), np.array([])
    return welch(samples, fs=sample_rate_hz, nperseg=nperseg)


def band_rms(freqs: np.ndarray, psd: np.ndarray, band: tuple) -> float:
    """RMS amplitude integrated over [lo, hi] Hz. PSD units are
    amplitude^2/Hz, so by Parseval's theorem the band variance is the
    integral of PSD over the band, and RMS is its square root. Since
    compute_psd's nperseg choice gives exactly 1 Hz bin spacing, the
    integral is just a sum of bin values (each bin already represents its
    own 1 Hz-wide contribution) — no need for trapz/interp here.
    """
    lo, hi = band
    if len(freqs) == 0:
        return 0.0
    mask = (freqs >= lo) & (freqs <= hi)
    if not np.any(mask):
        return 0.0
    return float(np.sqrt(np.sum(psd[mask])))


def psd_at_integer_bins(freqs: np.ndarray, psd: np.ndarray,
                         bin_freqs=PSD_BIN_FREQS_HZ) -> dict:
    """{freq_hz: amplitude} for each integer Hz in bin_freqs. Relies on
    compute_psd's nperseg choice putting bins exactly on integer Hz —
    falls back to nearest-bin lookup if that assumption doesn't hold
    (e.g. too few samples for a full nperseg-length segment)."""
    if len(freqs) == 0:
        return {f: 0.0 for f in bin_freqs}
    out = {}
    for f in bin_freqs:
        idx = int(np.argmin(np.abs(freqs - f)))
        out[f] = float(psd[idx]) if abs(freqs[idx] - f) < 1e-6 else _interp(freqs, psd, f)
    return out


def _interp(freqs: np.ndarray, psd: np.ndarray, f: float) -> float:
    if f <= freqs[0]:
        return float(psd[0])
    if f >= freqs[-1]:
        return float(psd[-1])
    return float(np.interp(f, freqs, psd))
