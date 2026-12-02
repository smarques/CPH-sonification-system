# Touch-triggered sample player with a rare "easter egg" voice

Arduino sketch for the **ESP32-S3 AI Smart Speaker** board (CPH 2027
sonification project). Touch the pad and a looping sample plays; let go and it
fades out and pauses. Now and then, very rarely, a second sample (a voice) is
layered on top of the loop.

## How it behaves

- **Touch and hold** the pad (GPIO 8, touch channel T8): the main sample
  (`mainFile`) fades in over `fadeMs` and plays. The LED ring (7 x WS2812B on
  GPIO 38) glows white, in step with the volume fade.
- **Release**: both fade out; the main sample pauses. The next touch resumes it
  from the same position. When the file ends it restarts from the beginning.
- **Easter egg**: while the pad is touched and the main sample is playing, the
  sketch rolls a die once per second of actual playing. With the default
  `eggOddsPerSec` of 600 the voice starts about once per 10 minutes of playing
  on average (it is random, so it can also come twice in a row or not for a
  long time). It never overlaps itself.
- While the voice plays, the main sample ducks by `duckDb` (default 12 dB) and
  comes back after the voice ends, with a 300 ms ramp each way.
- **Releasing the pad while the voice plays**: by default the voice stops for
  good; only the main sample resumes on the next touch, and the voice returns
  only through the random roll, from its start. Set `eggResumesAfterPause` to
  `true` to make it pause and resume from the same position instead.
- If the voice file is missing the easter egg disables itself (one log line)
  and everything else works as usual.

## SD card layout

Format the card as FAT32 and copy the files in `sdcard-example/sonif/` to
`/sonif/` on the card, plus your audio:

```
/sonif/provasample.mp3   main loop (required)
/sonif/voice.mp3         easter-egg sample (optional)
/sonif/config.json       settings (optional)
```

Audio files should be MP3, **44.1 kHz stereo**, and **64 kbps or higher**. The
voice must match the main file's sample rate and channels, otherwise it plays
at the wrong pitch.

## Settings: `/sonif/config.json`

The sketch reads this file **once at boot**; after editing it, reboot the
board (reset button or power cycle). Every key is optional. Missing keys, keys
of the wrong type and out-of-range values fall back to the default, and the
serial log names any key that was rejected. If the file is missing, is not
valid JSON, or is larger than 2048 bytes, all defaults are used. A ready-to-edit copy with the default values
is in `sdcard-example/sonif/config.json`.

| Key | Default | Meaning | Valid |
|---|---|---|---|
| `mainFile` | `/sonif/provasample.mp3` | Main looping sample | file path, 1 to 95 characters |
| `eggFile` | `/sonif/voice.mp3` | Easter-egg sample | file path, 1 to 95 characters |
| `eggOddsPerSec` | `600` | The voice starts with chance 1 in this number, rolled once per second of playing. Lower = more often (`3` is good for testing) | integer, 1 to 2147483647 |
| `overlayGain` | `1.5` | Voice level relative to the main sample. The scale is steep: `1.0` reference, `1.5` about +3.5 dB, `1.8` about +9 dB, `2.0` about +13 dB | > 0 and <= 3 |
| `duckDb` | `12` | How many dB the main sample is turned down while the voice plays. Higher = deeper duck. The voice level (`overlayGain`) is not affected | 6 to 40 |
| `eggResumesAfterPause` | `false` | `false`: voice stops when the pad is released. `true`: voice pauses and resumes in place | true / false |
| `playVolume` | `0.3` | Steady playing volume of the main sample (also scales the LED glow) | > 0 and <= 1 |
| `fadeMs` | `150` | Fade in/out time in milliseconds | integer >= 1 |
| `touchPress` | `87000` | Touch reading above which the pad counts as touched | integer, greater than `touchRelease` |
| `touchRelease` | `73000` | Touch reading below which the pad counts as released | integer >= 1 |
| `ledBrightness` | `60` | LED ring brightness. Keep it modest: 7 LEDs at full white can draw about 400 mA | 0 to 255 |
| `codecVolume` | `0.8` | Master volume of the audio codec | 0 to 1 |

If `touchRelease` is not lower than `touchPress`, both are reset to their
defaults, because touch detection would not work.

### Tips

- The touch values depend on the pad, cable and board. They were measured at
  about 60000 untouched and above 100000 touched. To re-measure, set
  `CALIBRATE_TOUCH` to `1` in the sketch, upload, and read the serial monitor
  (115200 baud); then set it back to `0`.
- A typical edit session: put the card in a computer, change
  `"eggOddsPerSec": 600` to `10`, put the card back, reset the board, touch the
  pad and wait.

## Building

- Board: ESP32-S3 (Arduino core `esp32` 3.x), serial monitor at 115200 baud.
- Libraries: [arduino-audio-tools](https://github.com/pschatzmann/arduino-audio-tools)
  (1.2.6), [arduino-audio-driver](https://github.com/pschatzmann/arduino-audio-driver),
  [SdFat](https://github.com/greiman/SdFat),
  [Adafruit NeoPixel](https://github.com/adafruit/Adafruit_NeoPixel),
  [ArduinoJson](https://arduinojson.org) 7.x.
- `CapacitiveButton.cpp/.h` are vendored in this folder (patched for the
  ESP32-S3).
- In `SdFatConfig.h`, `SD_CHIP_SELECT_MODE` must be `1`.

## Serial log

At 115200 baud the sketch prints lines such as `[TOUCH] play (fade in)`,
`[EGG] start` / `[EGG] done`, and, at boot, whether the voice file and
`config.json` were found and which values are in use.

## Design notes

The design documents and implementation plans are in
`docs/superpowers/specs/` and `docs/superpowers/plans/`.
