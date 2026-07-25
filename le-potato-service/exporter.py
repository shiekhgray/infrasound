"""Prometheus scrape target, per infrasound_prd.md item 9. Runs only an
HTTP endpoint locally on the Le Potato — no Prometheus server here; the
archive machine's Prometheus instance scrapes this over the network."""

from prometheus_client import Gauge, start_http_server


class Exporter:
    def __init__(self, port: int):
        self._band_rms = Gauge(
            "infrasound_band_rms",
            "RMS amplitude integrated over a frequency band",
            ["channel", "band"],
        )
        self._psd = Gauge(
            "infrasound_psd_amplitude",
            "Welch PSD amplitude at a given integer frequency bin",
            ["channel", "freq_hz"],
        )
        start_http_server(port)

    def update(self, channel: str, bands: dict, bins: dict):
        for band_name, rms in bands.items():
            self._band_rms.labels(channel=channel, band=band_name).set(rms)
        for freq_hz, amplitude in bins.items():
            self._psd.labels(channel=channel, freq_hz=str(freq_hz)).set(amplitude)
