#pragma once

#include <stdint.h>
#include <stdbool.h>

#define PIXMOB_FREQUENCY_HZ 868415000UL
#define PIXMOB_BIT_TIME_US  500
#define PIXMOB_FRAME_BITS   90
#define PIXMOB_GAP_BITS     9
#define PIXMOB_CELL_BITS    (PIXMOB_FRAME_BITS + PIXMOB_GAP_BITS)

#define PIXMOB_WAKE_REPETITIONS   336
#define PIXMOB_ACTION_REPETITIONS 20
#define PIXMOB_NOTE_REPETITIONS   3

typedef struct {
    uint8_t bits[PIXMOB_FRAME_BITS];
} PixmobFrame;

/** Frame that wakes the device (black, wake mode). */
void pixmob_frame_wake(PixmobFrame* frame);

/** Persistent colour frame for group 0. Channels are 0..255, reduced to 6 bits. */
void pixmob_frame_color(PixmobFrame* frame, uint8_t r, uint8_t g, uint8_t b);

/** Level (0/1) at a bit position of the repeated frame stream, including the inter-frame gap. */
bool pixmob_stream_bit(const PixmobFrame* frame, uint32_t position);
