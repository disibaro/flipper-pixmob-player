#include "pixmob_proto.h"

#include <stddef.h>

// 6-bit -> 8-bit line code table (see PROTOCOL.md of the reference project).
static const uint8_t line_code[64] = {
    0x84, 0xAC, 0x34, 0x2C, 0x66, 0x64, 0x35, 0x24, 0x62, 0x6A, 0x22, 0x2A, 0x26,
    0xB6, 0x32, 0x36, 0x49, 0x4D, 0x65, 0x45, 0x2D, 0x29, 0x61, 0x69, 0x42, 0x46,
    0x54, 0x56, 0x6D, 0x6C, 0x44, 0x4C, 0x8C, 0x8D, 0xA9, 0xAD, 0x89, 0x99, 0xA1,
    0x91, 0xA5, 0x25, 0x31, 0x21, 0x85, 0x95, 0xB1, 0xB5, 0x59, 0x51, 0x5A, 0x52,
    0x92, 0x9A, 0x4A, 0x8A, 0xA4, 0xB4, 0x96, 0x94, 0xB2, 0xA2, 0x86, 0xA6,
};

// 0xAA 0xAA followed by the "01" resynchronisation bits.
static const uint8_t preamble[18] = {1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 0, 1};

static uint16_t crc12(const uint8_t* data, size_t length) {
    uint16_t reg = 0xC69;
    for(size_t i = 0; i < length; i++) {
        for(int bit = 7; bit >= 0; bit--) {
            reg ^= (data[i] >> bit) & 1;
            reg = (reg & 1) ? (uint16_t)((reg >> 1) ^ 0x8F3) : (uint16_t)(reg >> 1);
            reg &= 0xFFF;
        }
    }
    return reg;
}

static void build_frame(PixmobFrame* frame, const uint8_t body[7]) {
    uint8_t payload[9];
    for(int i = 0; i < 7; i++) {
        payload[i + 1] = line_code[body[i] & 0x3F];
    }
    uint16_t crc = crc12(&payload[1], 7);
    payload[0] = line_code[crc & 0x3F];
    payload[8] = line_code[(crc >> 6) & 0x3F];

    uint32_t n = 0;
    for(int i = 0; i < 18; i++) {
        frame->bits[n++] = preamble[i];
    }
    for(int i = 0; i < 9; i++) {
        for(int bit = 7; bit >= 0; bit--) {
            frame->bits[n++] = (payload[i] >> bit) & 1;
        }
    }
}

void pixmob_frame_wake(PixmobFrame* frame) {
    // mode, green, red, blue, attack/random, release/hold, group
    const uint8_t body[7] = {0, 0, 0, 0, 8, 15, 0};
    build_frame(frame, body);
}

void pixmob_frame_color(PixmobFrame* frame, uint8_t r, uint8_t g, uint8_t b) {
    const uint8_t body[7] = {0x11, g >> 2, r >> 2, b >> 2, 0, 7, 0};
    build_frame(frame, body);
}

bool pixmob_stream_bit(const PixmobFrame* frame, uint32_t position) {
    uint32_t index = position % PIXMOB_CELL_BITS;
    return index < PIXMOB_FRAME_BITS ? frame->bits[index] : false;
}
