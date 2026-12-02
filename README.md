# Pixmob MIDI Player (Flipper Zero)

A Flipper Zero app that plays a MIDI file on the built-in buzzer and mirrors the notes as colours on a
**PixMob Wave2 / Waveband 2 ("Tourmaline")** RF LED band, using the Flipper's Sub-GHz radio
(868.415 MHz OOK).

The RF protocol comes from the
[pixmob-wave2-flipper-zero](https://github.com/weeknds/pixmob-wave2-flipper-zero) project (MIT, see its
`PROTOCOL.md`). This app re-implements its frame encoder in C.

## Install
Copy `dist/pixmob_midi_player.fap` to `/ext/apps/Sub-GHz/` on the Flipper's SD card, or build and launch it
(see [Build](#build)). Put your `.mid` files in `/ext/midi` (created automatically if missing).

## Usage
1. **Select song** – file browser starting in `/ext/midi` (`.mid` files, max 64 KB).
2. **Wake device** – ~17 s wake burst, then the band shows white. Do this first; the band sleeps
   aggressively and colour commands only work on an awake band.
3. **Play** – plays the song and sends colours to the band.
4. **Turn off** – wake burst (~17 s), a white colour, then OFF. (The band ignores OFF unless a colour
   command arrives first.)

### Controls while playing
| Key | Action |
|---|---|
| OK | Mute / unmute the Flipper buzzer (lights keep changing) |
| Back | Stop playback (the band is left white) |

The mute choice is kept for the rest of the session.

## How it works
- **Audio:** the buzzer is monophonic, so when several notes sound together the highest one wins.
  Percussion (MIDI channel 10) is ignored. Standard MIDI files (format 0/1, PPQ timing) are supported;
  SMPTE timing is not.
- **Colour:** chosen by pitch class (C, C#, D … B) → 12 hues around the colour wheel, so every semitone
  change is visible whatever octave the song is in:

  | C | C# | D | D# | E | F | F# | G | G# | A | A# | B |
  |---|---|---|---|---|---|---|---|---|---|---|---|
  | red | orange | gold | yellow | lime | green | aqua | cyan | sky blue | blue | purple | magenta |

  A 3-frame colour burst (~150 ms) is sent when the colour changes and the radio is idle, so audio
  timing is never blocked. Very fast passages may skip some colours.
- **Radio:** persistent-colour frames for group 0 (the universal group), 6 bits per channel, in steps
  of four. The OOK 650 kHz radio preset is embedded in `radio.c` because the SDK does not export it.

## Project layout
| File | Purpose |
|---|---|
| `application.fam` | App manifest (id, icon, category) |
| `pixmob_player.c` | UI: menu, file browser, playing screen |
| `player.c` / `player.h` | MIDI parsing, playback, note → colour, wake / off sequences |
| `radio.c` / `radio.h` | Async Sub-GHz transmit of repeated frames |
| `pixmob_proto.c` / `pixmob_proto.h` | PixMob frame encoding (6b/8b line code, CRC-12) |
| `icon.png` | 10×10 1-bit app icon |

## Build
Requires Python 3 and [ufbt](https://github.com/flipperdevices/flipperzero-ufbt).
```
pip install ufbt
ufbt                 # builds dist/pixmob_midi_player.fap
ufbt launch          # builds, installs and runs on a connected Flipper
```
The app was developed against the **Unleashed** firmware SDK. To build for it, or to match your own firmware:
```
ufbt update --index-url=https://up.unleashedflip.com/directory.json -c release   # Unleashed
ufbt update -c release                                                            # official
```
A `.fap` must match your firmware's API version; rebuild after updating the firmware.

## Notes and limitations
- Transmitting on 868.415 MHz must be allowed in your region/firmware (the app checks this and shows
  "TX not allowed here").
- Only the highest note plays; very large MIDI files (>64 KB) are rejected.
- If the band stops responding, wake it again (or remove its battery briefly), then retry.
- Use at your own risk, and only on bands you own.

## Credits and license
Protocol research and reference signals: [weeknds/pixmob-wave2-flipper-zero](https://github.com/weeknds/pixmob-wave2-flipper-zero)
(MIT). This project is released into the public domain under the Unlicense (see `LICENSE`): free for
anyone to use, modify and distribute.
