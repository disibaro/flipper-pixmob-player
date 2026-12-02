#include "radio.h"

#include <furi.h>
#include <furi_hal.h>
#include <lib/toolbox/level_duration.h>

typedef struct {
    PixmobFrame frame;
    uint32_t total_bits;
    volatile uint32_t position;
    volatile bool abort;
    bool active;
} TxJob;

// OOK 650 kHz async preset: {register, value} pairs, zero-terminated, followed by the PA table.
static const uint8_t ook650_preset[] = {
    0x02, 0x0D, // IOCFG0: GDO0 async serial data
    0x03, 0x07, // FIFOTHR
    0x08, 0x32, // PKTCTRL0: async serial, infinite packet
    0x0B, 0x06, // FSCTRL1
    0x14, 0x00, // MDMCFG0
    0x13, 0x00, // MDMCFG1
    0x12, 0x30, // MDMCFG2: ASK/OOK, no sync
    0x11, 0x32, // MDMCFG3
    0x10, 0x17, // MDMCFG4: 650 kHz bandwidth
    0x15, 0x15, // DEVIATN
    0x18, 0x18, // MCSM0
    0x19, 0x18, // FOCCFG
    0x1D, 0x91, // AGCCTRL0
    0x1C, 0x00, // AGCCTRL1
    0x1B, 0x07, // AGCCTRL2
    0x20, 0xFB, // WORCTRL
    0x22, 0x11, // FREND0
    0x21, 0xB6, // FREND1
    0x00, 0x00, // end of registers
    0x00, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // PA table
};

static TxJob job;
static bool radio_is_open = false;

static LevelDuration tx_callback(void* context) {
    UNUSED(context);
    if(job.abort || job.position >= job.total_bits) {
        return level_duration_reset();
    }
    uint32_t pos = job.position;
    bool level = pixmob_stream_bit(&job.frame, pos);
    uint32_t run = 1;
    while(pos + run < job.total_bits && pixmob_stream_bit(&job.frame, pos + run) == level) {
        run++;
    }
    job.position = pos + run;
    return level_duration_make(level, run * PIXMOB_BIT_TIME_US);
}

bool radio_open(void) {
    if(radio_is_open) return true;
    furi_hal_subghz_reset();
    furi_hal_subghz_idle();
    furi_hal_subghz_load_custom_preset(ook650_preset);
    if(!furi_hal_region_is_frequency_allowed(PIXMOB_FREQUENCY_HZ)) {
        furi_hal_subghz_sleep();
        return false;
    }
    furi_hal_subghz_set_frequency_and_path(PIXMOB_FREQUENCY_HZ);
    furi_hal_subghz_idle();
    job.active = false;
    radio_is_open = true;
    return true;
}

void radio_close(void) {
    if(!radio_is_open) return;
    radio_abort();
    furi_hal_subghz_sleep();
    radio_is_open = false;
}

static void radio_release(void) {
    if(job.active && furi_hal_subghz_is_async_tx_complete()) {
        furi_hal_subghz_stop_async_tx();
        job.active = false;
    }
}

bool radio_busy(void) {
    if(!job.active) return false;
    if(furi_hal_subghz_is_async_tx_complete()) {
        radio_release();
        return false;
    }
    return true;
}

bool radio_start(const PixmobFrame* frame, uint32_t repetitions) {
    if(!radio_is_open) return false;
    while(radio_busy()) furi_delay_ms(1);

    job.frame = *frame;
    job.total_bits = repetitions * PIXMOB_CELL_BITS;
    job.position = 0;
    job.abort = false;
    if(!furi_hal_subghz_start_async_tx(tx_callback, NULL)) return false;
    job.active = true;
    return true;
}

void radio_abort(void) {
    if(!job.active) return;
    job.abort = true;
    while(!furi_hal_subghz_is_async_tx_complete()) furi_delay_ms(1);
    furi_hal_subghz_stop_async_tx();
    job.active = false;
}

bool radio_send_blocking(
    const PixmobFrame* frame,
    uint32_t repetitions,
    volatile bool* stop,
    volatile uint8_t* progress) {
    if(!radio_start(frame, repetitions)) return false;
    while(radio_busy()) {
        if(stop && *stop) {
            radio_abort();
            return false;
        }
        if(progress && job.total_bits) {
            *progress = (uint8_t)(((uint64_t)job.position * 100) / job.total_bits);
        }
        furi_delay_ms(50);
    }
    if(progress) *progress = 100;
    return true;
}
