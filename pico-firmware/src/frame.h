#ifndef FRAME_H
#define FRAME_H

#include <stddef.h>
#include <stdint.h>

// Binary frame format for the Pico -> Le Potato USB CDC stream. Replaces the
// bring-up text lines ("G,<count>,<raw>" / "A,<count>,<x>,<y>,<z>") — see
// pico-firmware/README.md "Known limitations" for why text framing couldn't
// keep up with the target sample rates.
//
// Layout (little-endian), 20 bytes fixed:
//
//   offset  size  field
//   0       2     sync: FRAME_SYNC0, FRAME_SYNC1
//   2       1     source tag (FRAME_SOURCE_*)
//   3       4     per-channel monotonic sample counter (uint32)
//   7       12    payload: 3x int32, sign-extended raw ADC/accel counts.
//                 Geophone uses slot 0 only; slots 1-2 are zero padding.
//   19      1     CRC-8 (poly 0x07, init 0x00, no reflection) over bytes
//                 2..18 (source + counter + payload)
//
// Fixed-size (rather than length-prefixed) despite the geophone's 8 bytes of
// padding: total stream throughput (225 frames/sec x 20 bytes) is a few
// KB/sec, far under USB CDC's limits, so the padding costs nothing and
// keeps the host parser simple (always read exactly FRAME_SIZE bytes).
//
// The 2-byte sync (vs. 1 byte) and CRC-8 (vs. a plain XOR checksum) both
// exist for the same reason: recovering cleanly if the host's read position
// ever slips relative to the frame boundaries (dropped byte, host started
// reading mid-stream, Pico reset mid-frame). A 1-byte marker collides with
// real ADC data too often during a byte-by-byte resync scan; CRC-8 catches
// corruption patterns (e.g. two same-position bit flips in different bytes)
// that XOR would miss.

#define FRAME_SYNC0 0xAAu
#define FRAME_SYNC1 0x55u

// 0x00 is a one-shot marker sent once at boot (see main.c), not a
// per-sample source — lets the host detect a fresh Pico
// boot/reset and re-anchor its wall-clock reference instead of assuming the
// first bytes it happens to see are sample zero.
#define FRAME_SOURCE_STREAM_START 0x00u
#define FRAME_SOURCE_GEOPHONE     0x01u
#define FRAME_SOURCE_ACCEL        0x02u

#define FRAME_SIZE 20

// Encodes one frame into `out` (must be at least FRAME_SIZE bytes). `values`
// holds up to 3 int32 payload slots; unused slots (e.g. geophone's 2nd/3rd)
// must be passed as 0.
void frame_encode(uint8_t *out, uint8_t source, uint32_t counter,
                   const int32_t values[3]);

uint8_t frame_crc8(const uint8_t *data, size_t len);

#endif
