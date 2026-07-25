#include "frame.h"

// CRC-8, polynomial 0x07 (x^8+x^2+x+1), initial value 0x00, no input/output
// reflection ("CRC-8/SMBUS" variant) — chosen over a plain XOR checksum
// because it also catches even-numbered/same-position bit errors and short
// burst errors, at negligible extra compute for a 17-byte span. See frame.h
// for why the checksum matters here (frame resync, not link-level
// corruption — USB already CRCs the link itself).
uint8_t frame_crc8(const uint8_t *data, size_t len) {
    uint8_t crc = 0x00u;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 0x80u) ? (uint8_t)((crc << 1) ^ 0x07u) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

void frame_encode(uint8_t *out, uint8_t source, uint32_t counter, const int32_t values[3]) {
    out[0] = FRAME_SYNC0;
    out[1] = FRAME_SYNC1;
    out[2] = source;

    out[3] = (uint8_t)(counter & 0xFFu);
    out[4] = (uint8_t)((counter >> 8) & 0xFFu);
    out[5] = (uint8_t)((counter >> 16) & 0xFFu);
    out[6] = (uint8_t)((counter >> 24) & 0xFFu);

    for (int i = 0; i < 3; i++) {
        uint32_t v = (uint32_t)values[i];
        out[7 + i * 4 + 0] = (uint8_t)(v & 0xFFu);
        out[7 + i * 4 + 1] = (uint8_t)((v >> 8) & 0xFFu);
        out[7 + i * 4 + 2] = (uint8_t)((v >> 16) & 0xFFu);
        out[7 + i * 4 + 3] = (uint8_t)((v >> 24) & 0xFFu);
    }

    out[19] = frame_crc8(&out[2], 17);
}
