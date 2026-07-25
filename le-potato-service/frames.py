"""Binary frame wire format shared by the Pico firmware and this service.
See pico-firmware/README.md "Binary frame format" for the full layout and
design rationale (2-byte sync, CRC-8, fixed size, stream-start marker).

Single source of truth for the decode side — serial_reader.py and
decode_frames.py both import from here rather than each re-implementing
CRC-8/parsing, so the two can't silently drift out of sync with each other.
"""

FRAME_SIZE = 20
SYNC0 = 0xAA
SYNC1 = 0x55

SOURCE_STREAM_START = 0x00
SOURCE_GEOPHONE = 0x01
SOURCE_ACCEL = 0x02

SOURCE_NAMES = {
    SOURCE_STREAM_START: "stream_start",
    SOURCE_GEOPHONE: "geophone",
    SOURCE_ACCEL: "accelerometer",
}

# Nominal configured rates - pico-firmware/src/ads1256.h (100 SPS) and
# adxl355.h (125 Hz ODR). Used for wall-clock reconstruction and PSD
# windowing; not independently measured from the wire.
GEOPHONE_SAMPLE_RATE_HZ = 100.0
ACCEL_SAMPLE_RATE_HZ = 125.0


def crc8(data: bytes) -> int:
    """CRC-8, poly 0x07, init 0x00, no reflection — must match
    pico-firmware/src/frame.c's frame_crc8() exactly."""
    crc = 0x00
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = ((crc << 1) ^ 0x07) & 0xFF if crc & 0x80 else (crc << 1) & 0xFF
    return crc


def parse_frame(frame: bytes):
    """Decodes a validated FRAME_SIZE-byte frame into (source, counter,
    values). Does not check sync/CRC — callers (serial_reader.py) do that
    before calling this."""
    if len(frame) != FRAME_SIZE:
        raise ValueError(f"expected {FRAME_SIZE}-byte frame, got {len(frame)}")
    source = frame[2]
    counter = int.from_bytes(frame[3:7], "little")
    values = [
        int.from_bytes(frame[7:11], "little", signed=True),
        int.from_bytes(frame[11:15], "little", signed=True),
        int.from_bytes(frame[15:19], "little", signed=True),
    ]
    return source, counter, values
