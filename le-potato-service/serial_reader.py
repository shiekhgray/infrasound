"""Reads the Pico's binary frame stream from a USB CDC serial device."""

import logging
import os
import termios

from frames import FRAME_SIZE, SYNC0, SYNC1, crc8, parse_frame

log = logging.getLogger("infrasound.serial")


class SerialReader:
    """Yields decoded (source, counter, values) frames from `port`,
    resyncing on the sync marker + CRC-8 whenever the read position slips
    relative to frame boundaries (dropped byte, attaching mid-stream, Pico
    reset mid-frame) — see frame.h in pico-firmware for the rationale.
    """

    def __init__(self, port: str):
        self._fd = self._open_raw(port)

    @staticmethod
    def _open_raw(path: str) -> int:
        fd = os.open(path, os.O_RDONLY)
        attrs = termios.tcgetattr(fd)
        # cfmakeraw equivalent: no canonical mode, no echo, no signal chars,
        # no CR/LF translation on input — read exactly the bytes the Pico
        # sends, since this is a binary protocol.
        attrs[0] &= ~(termios.IGNBRK | termios.BRKINT | termios.PARMRK | termios.ISTRIP
                      | termios.INLCR | termios.IGNCR | termios.ICRNL | termios.IXON)
        attrs[1] &= ~termios.OPOST
        attrs[2] &= ~(termios.CSIZE | termios.PARENB)
        attrs[2] |= termios.CS8
        attrs[3] &= ~(termios.ECHO | termios.ECHONL | termios.ICANON | termios.ISIG | termios.IEXTEN)
        attrs[6][termios.VMIN] = 1
        attrs[6][termios.VTIME] = 0
        termios.tcsetattr(fd, termios.TCSANOW, attrs)
        return fd

    def _read_exact(self, n: int) -> bytes:
        buf = b""
        while len(buf) < n:
            chunk = os.read(self._fd, n - len(buf))
            if not chunk:
                raise EOFError("serial device closed")
            buf += chunk
        return buf

    def frames(self):
        """Generator yielding (source, counter, values) tuples forever."""
        pending = b""
        while True:
            if len(pending) < 2:
                pending += os.read(self._fd, 1)
                continue
            if pending[0] != SYNC0 or pending[1] != SYNC1:
                pending = pending[1:]
                continue

            frame = pending + self._read_exact(FRAME_SIZE - 2)
            expected_crc = crc8(frame[2:19])
            if expected_crc != frame[19]:
                log.warning("CRC mismatch (got %02x, want %02x), resyncing",
                            frame[19], expected_crc)
                pending = frame[1:2]  # drop only the leading sync byte, rescan
                continue

            pending = b""
            yield parse_frame(frame)

    def close(self):
        os.close(self._fd)
