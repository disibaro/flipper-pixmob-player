#pragma once

#include <stdint.h>
#include <stdbool.h>

typedef struct {
    char title[48];
    char message[40];
    volatile int16_t note; // currently sounding MIDI note or -1
    volatile int16_t color; // palette index being shown or -1
    volatile uint8_t progress; // 0..100
    volatile bool stop;
    volatile bool mute;
    volatile bool running;
} PlayerState;

/** Colour used for a MIDI note (also used for the on-screen swatch name). */
const char* player_color_name(int color_index);

/** Plays a .mid file on the speaker and mirrors it to the PixMob device. Blocks until done. */
bool player_play_file(const char* path, PlayerState* state);

/** Wake the device (long burst) then show white. */
bool player_wake_device(PlayerState* state);

/** Turn the device off. */
bool player_turn_off(PlayerState* state);
