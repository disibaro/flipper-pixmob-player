#include "player.h"
#include "radio.h"

#include <furi.h>
#include <furi_hal.h>
#include <storage/storage.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define MAX_TRACKS    16
#define MAX_FILE_SIZE (64 * 1024)
#define SPEAKER_VOL   0.5f

typedef struct {
    const char* name;
    uint8_t r, g, b;
} PaletteColor;

// One hue per pitch class (C..B) around the colour wheel, so every semitone changes colour
// regardless of the octave the song sits in.
static const PaletteColor palette[] = {
    {"C Red", 252, 0, 0},
    {"C# Orange", 252, 80, 0},
    {"D Gold", 252, 160, 0},
    {"D# Yellow", 252, 252, 0},
    {"E Lime", 128, 252, 0},
    {"F Green", 0, 252, 0},
    {"F# Aqua", 0, 252, 160},
    {"G Cyan", 0, 252, 252},
    {"G# Sky", 0, 128, 252},
    {"A Blue", 0, 0, 252},
    {"A# Purple", 128, 0, 252},
    {"B Magenta", 252, 0, 252},
};
#define PALETTE_SIZE (sizeof(palette) / sizeof(palette[0]))

const char* player_color_name(int color_index) {
    if(color_index < 0 || color_index >= (int)PALETTE_SIZE) return "-";
    return palette[color_index].name;
}

static int note_to_color(int note) {
    return note % (int)PALETTE_SIZE;
}

typedef enum {
    EventNone,
    EventNoteOn,
    EventNoteOff,
    EventAllOff,
    EventTempo,
} EventKind;

typedef struct {
    const uint8_t* start;
    const uint8_t* p;
    const uint8_t* end;
    uint32_t next_tick;
    uint8_t running;
    bool done;
    EventKind kind;
    uint8_t channel;
    uint8_t note;
    uint32_t tempo;
} Track;

static bool read_vlq(Track* t, uint32_t* out) {
    uint32_t value = 0;
    for(int i = 0; i < 4; i++) {
        if(t->p >= t->end) return false;
        uint8_t b = *t->p++;
        value = (value << 7) | (b & 0x7F);
        if(!(b & 0x80)) {
            *out = value;
            return true;
        }
    }
    return false;
}

// Reads the next event of a track into the track's event fields.
static void track_load_next(Track* t) {
    t->kind = EventNone;
    uint32_t delta;
    if(t->done || !read_vlq(t, &delta)) {
        t->done = true;
        return;
    }
    t->next_tick += delta;
    if(t->p >= t->end) {
        t->done = true;
        return;
    }

    uint8_t status = *t->p;
    if(status & 0x80) {
        t->p++;
        t->running = (status < 0xF0) ? status : 0;
    } else {
        status = t->running;
        if(!status) {
            t->done = true;
            return;
        }
    }

    if(status == 0xFF) {
        if(t->p >= t->end) {
            t->done = true;
            return;
        }
        uint8_t type = *t->p++;
        uint32_t len;
        if(!read_vlq(t, &len) || t->p + len > t->end) {
            t->done = true;
            return;
        }
        if(type == 0x2F) {
            t->done = true;
        } else if(type == 0x51 && len == 3) {
            t->tempo = ((uint32_t)t->p[0] << 16) | ((uint32_t)t->p[1] << 8) | t->p[2];
            t->kind = EventTempo;
        }
        t->p += len;
    } else if(status == 0xF0 || status == 0xF7) {
        uint32_t len;
        if(!read_vlq(t, &len) || t->p + len > t->end) {
            t->done = true;
            return;
        }
        t->p += len;
    } else {
        uint8_t type = status & 0xF0;
        uint8_t need = (type == 0xC0 || type == 0xD0) ? 1 : 2;
        if(t->p + need > t->end) {
            t->done = true;
            return;
        }
        uint8_t d1 = t->p[0];
        uint8_t d2 = need == 2 ? t->p[1] : 0;
        t->p += need;
        t->channel = status & 0x0F;
        t->note = d1 & 0x7F;
        if(type == 0x90) {
            t->kind = d2 ? EventNoteOn : EventNoteOff;
        } else if(type == 0x80) {
            t->kind = EventNoteOff;
        } else if(type == 0xB0 && (d1 == 120 || d1 == 123)) {
            t->kind = EventAllOff;
        }
    }
}

typedef struct {
    Track tracks[MAX_TRACKS];
    uint8_t track_count;
    uint16_t division;
    uint32_t total_bytes;
    uint8_t* data;
} Song;

static uint32_t be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static uint16_t be16(const uint8_t* p) {
    return (uint16_t)((p[0] << 8) | p[1]);
}

static const char* song_load(Song* song, const char* path) {
    memset(song, 0, sizeof(Song));
    const char* error = NULL;
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);

    do {
        if(!storage_file_open(file, path, FSAM_READ, FSOM_OPEN_EXISTING)) {
            error = "Cannot open file";
            break;
        }
        uint64_t size = storage_file_size(file);
        if(size < 14 || size > MAX_FILE_SIZE) {
            error = "File too big (max 64KB)";
            break;
        }
        if(memmgr_heap_get_max_free_block() < size + 2048) {
            error = "Not enough memory";
            break;
        }
        song->data = malloc(size);
        if(storage_file_read(file, song->data, size) != size) {
            error = "Read error";
            break;
        }
        const uint8_t* d = song->data;
        if(memcmp(d, "MThd", 4) != 0 || be32(d + 4) < 6) {
            error = "Not a MIDI file";
            break;
        }
        song->division = be16(d + 12);
        if(song->division == 0 || (song->division & 0x8000)) {
            error = "SMPTE timing unsupported";
            break;
        }
        uint32_t pos = 8 + be32(d + 4);
        while(pos + 8 <= size && song->track_count < MAX_TRACKS) {
            uint32_t len = be32(d + pos + 4);
            pos += 8;
            if(len > size - pos) len = size - pos;
            if(memcmp(d + pos - 8, "MTrk", 4) == 0) {
                Track* t = &song->tracks[song->track_count++];
                t->start = d + pos;
                t->p = t->start;
                t->end = t->start + len;
                song->total_bytes += len;
            }
            pos += len;
        }
        if(song->track_count == 0) error = "No tracks";
    } while(false);

    storage_file_free(file);
    furi_record_close(RECORD_STORAGE);
    return error;
}

static void set_message(PlayerState* state, const char* msg) {
    snprintf(state->message, sizeof(state->message), "%s", msg);
}

typedef struct {
    PlayerState* state;
    int sent_color;
    bool speaker;
} Output;

static void send_color(const PaletteColor* c, int count) {
    PixmobFrame frame;
    pixmob_frame_color(&frame, c->r, c->g, c->b);
    radio_start(&frame, count);
}

// Sends the wanted colour as soon as the radio is idle. Never blocks the audio timing.
static void pump_color(Output* out, int wanted) {
    if(wanted < 0 || wanted == out->sent_color || radio_busy()) return;
    send_color(&palette[wanted], PIXMOB_NOTE_REPETITIONS);
    out->sent_color = wanted;
    out->state->color = wanted;
}

static int highest_note(const uint8_t held[16][16]) {
    for(int note = 127; note >= 0; note--) {
        for(int ch = 0; ch < 16; ch++) {
            if(ch == 9) continue; // percussion
            if(held[ch][note >> 3] & (1 << (note & 7))) return note;
        }
    }
    return -1;
}

static void speaker_note(Output* out, int note) {
    if(!out->speaker) return;
    if(note < 0 || out->state->mute) {
        furi_hal_speaker_stop();
        return;
    }
    float freq = 440.0f * powf(2.0f, (note - 69) / 12.0f);
    if(freq < 20.0f || freq > 15000.0f) {
        furi_hal_speaker_stop();
    } else {
        furi_hal_speaker_start(freq, SPEAKER_VOL);
    }
}

static void finish_white(void) {
    PixmobFrame frame;
    pixmob_frame_color(&frame, 252, 252, 252);
    volatile bool never = false;
    radio_send_blocking(&frame, PIXMOB_ACTION_REPETITIONS, &never, NULL);
}

bool player_play_file(const char* path, PlayerState* state) {
    Song* song = malloc(sizeof(Song));
    const char* error = song_load(song, path);
    if(error) {
        set_message(state, error);
        free(song->data);
        free(song);
        return false;
    }
    if(!radio_open()) {
        set_message(state, "TX not allowed here");
        free(song->data);
        free(song);
        return false;
    }

    Output out = {.state = state, .sent_color = -1, .speaker = false};
    out.speaker = furi_hal_speaker_acquire(1000);

    uint8_t held[16][16];
    memset(held, 0, sizeof(held));
    uint32_t tempo = 500000;
    uint32_t cur_tick = 0;
    uint64_t song_us = 0;
    int shown_note = -2;
    bool dirty = true;
    bool muted_applied = state->mute;
    uint32_t last_progress = 0;

    for(uint8_t i = 0; i < song->track_count; i++) track_load_next(&song->tracks[i]);

    set_message(state, "Playing");
    uint32_t t0 = furi_get_tick();

    while(!state->stop) {
        Track* next = NULL;
        for(uint8_t i = 0; i < song->track_count; i++) {
            Track* t = &song->tracks[i];
            if(t->done && t->kind == EventNone) continue;
            if(!next || t->next_tick < next->next_tick) next = t;
        }
        if(!next) break;

        if(next->next_tick > cur_tick) {
            if(dirty) {
                int note = highest_note(held);
                if(note != shown_note) {
                    shown_note = note;
                    state->note = note;
                    speaker_note(&out, note);
                    if(note >= 0) pump_color(&out, note_to_color(note));
                }
                dirty = false;
            }
            song_us += (uint64_t)(next->next_tick - cur_tick) * tempo / song->division;
            cur_tick = next->next_tick;
            while(!state->stop && (furi_get_tick() - t0) < (uint32_t)(song_us / 1000)) {
                if(state->mute != muted_applied) {
                    muted_applied = state->mute;
                    speaker_note(&out, shown_note);
                }
                if(shown_note >= 0) pump_color(&out, note_to_color(shown_note));
                furi_delay_ms(2);
            }
            if(state->stop) break;
        }

        switch(next->kind) {
        case EventNoteOn:
            held[next->channel][next->note >> 3] |= 1 << (next->note & 7);
            dirty = true;
            break;
        case EventNoteOff:
            held[next->channel][next->note >> 3] &= ~(1 << (next->note & 7));
            dirty = true;
            break;
        case EventAllOff:
            memset(held[next->channel], 0, 16);
            dirty = true;
            break;
        case EventTempo:
            if(next->tempo) tempo = next->tempo;
            break;
        default:
            break;
        }
        track_load_next(next);

        uint32_t now = furi_get_tick();
        if(now - last_progress > 250) {
            last_progress = now;
            uint32_t used = 0;
            for(uint8_t i = 0; i < song->track_count; i++) {
                used += song->tracks[i].p - song->tracks[i].start;
            }
            state->progress = song->total_bytes ? (uint8_t)((uint64_t)used * 100 / song->total_bytes) : 0;
        }
    }

    bool completed = !state->stop;
    if(out.speaker) {
        furi_hal_speaker_stop();
        furi_hal_speaker_release();
    }
    state->note = -1;
    state->progress = 100;
    radio_abort();
    finish_white();
    radio_close();
    set_message(state, completed ? "Finished" : "Stopped");

    free(song->data);
    free(song);
    return completed;
}

bool player_wake_device(PlayerState* state) {
    if(!radio_open()) {
        set_message(state, "TX not allowed here");
        return false;
    }
    PixmobFrame frame;

    set_message(state, "Waking (~17s)...");
    pixmob_frame_wake(&frame);
    bool ok = radio_send_blocking(&frame, PIXMOB_WAKE_REPETITIONS, &state->stop, &state->progress);
    if(ok) {
        set_message(state, "Showing white");
        pixmob_frame_color(&frame, 252, 252, 252);
        ok = radio_send_blocking(&frame, PIXMOB_ACTION_REPETITIONS, &state->stop, NULL);
    }
    radio_close();
    set_message(state, ok ? "Device awake" : "Cancelled");
    return ok;
}

bool player_turn_off(PlayerState* state) {
    if(!radio_open()) {
        set_message(state, "TX not allowed here");
        return false;
    }
    PixmobFrame frame;
    set_message(state, "Waking (~17s)...");
    pixmob_frame_wake(&frame);
    bool ok = radio_send_blocking(&frame, PIXMOB_WAKE_REPETITIONS, &state->stop, &state->progress);
    if(ok) {
        // The band ignores OFF straight after the wake burst; a colour command first makes it accept it.
        pixmob_frame_color(&frame, 252, 252, 252);
        ok = radio_send_blocking(&frame, PIXMOB_ACTION_REPETITIONS, &state->stop, NULL);
    }
    if(ok) {
        set_message(state, "Turning off...");
        pixmob_frame_color(&frame, 0, 0, 0);
        ok = radio_send_blocking(&frame, PIXMOB_ACTION_REPETITIONS, &state->stop, NULL);
    }
    radio_close();
    set_message(state, ok ? "Device off" : "Cancelled");
    return ok;
}
