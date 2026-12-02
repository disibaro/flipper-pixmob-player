#pragma once

#include "pixmob_proto.h"

/** Prepares the internal CC1101 for 868.415 MHz OOK transmission. */
bool radio_open(void);
void radio_close(void);

/** Starts transmitting `repetitions` copies of a frame asynchronously. Waits for any previous burst. */
bool radio_start(const PixmobFrame* frame, uint32_t repetitions);

/** True while a burst is still on air. */
bool radio_busy(void);

/** Aborts the current burst (if any) and releases the radio. */
void radio_abort(void);

/** Transmits a burst and blocks until finished. `stop` aborts early. Returns burst progress via `progress` (0..100). */
bool radio_send_blocking(
    const PixmobFrame* frame,
    uint32_t repetitions,
    volatile bool* stop,
    volatile uint8_t* progress);
