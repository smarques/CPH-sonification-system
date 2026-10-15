# SD-card JSON configuration: design

Date: 2026-10-15
Sketch: `testaudio_sp32s3_ai_smart_speaker_play_from_card.ino`
Builds on: `2026-10-15-easter-egg-overlay-design.md`

## Goal
Let the user change tuning values by editing `/sonif/config.json` on the SD
card instead of re-uploading firmware. The file is read once at boot; a change
takes effect after a reboot.

## File and keys
Path: `/sonif/config.json`. Every key is optional; values shown are today's
defaults and stay in the code as the defaults.

```json
{
  "mainFile": "/sonif/provasample.mp3",
  "eggFile": "/sonif/voice.mp3",
  "eggOddsPerSec": 600,
  "overlayGain": 1.5,
  "eggResumesAfterPause": false,
  "playVolume": 0.3,
  "fadeMs": 150,
  "touchPress": 87000,
  "touchRelease": 73000,
  "ledBrightness": 60,
  "codecVolume": 0.8
}
```

| Key | Replaces | Valid range |
|---|---|---|
| mainFile | `loopFile` | non-empty string |
| eggFile | `EGG_FILE` | non-empty string |
| eggOddsPerSec | `EGG_ODDS_PER_SEC` | integer 1..2147483647 (INT32_MAX: the sketch passes it to the signed 32-bit `random()`) |
| overlayGain | `OVERLAY_GAIN` | 0 < x <= 3 |
| eggResumesAfterPause | `EGG_RESUMES_AFTER_PAUSE` | boolean |
| playVolume | `PLAY_VOLUME` | 0 < x <= 1 |
| fadeMs | `FADE_MS` | integer >= 1 |
| touchPress | `TOUCH_PRESS_THRESHOLD` | integer, > touchRelease |
| touchRelease | `TOUCH_RELEASE_THRESHOLD` | integer >= 1, < touchPress |
| ledBrightness | `ledRing.setBrightness` | integer 0..255 |
| codecVolume | `kit.setVolume` | 0..1 |

`CALIBRATE_TOUCH` stays a compile-time switch (not a config key).

## Behaviour
- **Defaults first.** A `Config` struct holds the values, initialised from the
  existing constants. Loading overrides only keys that are present, of the
  right type, and in range. Anything else keeps its default and logs the key
  name once (`[CFG] bad value for <key>, using default`).
- **Missing file:** run entirely on defaults; log one line.
- **Unparseable JSON or file too large (> 2 KB):** same as missing; log the
  parse error. Never crash, never block boot.
- **Cross-key rule:** if the resulting touchRelease >= touchPress, both revert
  to their defaults (hysteresis would otherwise break touch).
- **Log the result:** after loading, one line with the final values so the
  user can confirm what the board actually used.
- **Reload:** boot only.

## Architecture
- Parser: ArduinoJson 7.4.3 (already installed). A `JsonDocument` local to
  `loadConfig()`, freed on return; no global JSON state.
- `Config appCfg` (plain struct; not `cfg`, which `setup()` already uses for the kit config) is the single source of truth at runtime. Former
  constants/defines become `appCfg.<field>`; the compile-time values remain only
  as the struct's initial defaults.
- `bool loadConfig()` reads through `source.getAudioFs()` (the one SdFat
  instance), so it must run after `player.begin()` has mounted the card.
- **Load order in `setup()`:** the card mounts inside `player.begin()`, but the
  consumers of these values are currently set earlier. Reorder so that
  `player.begin()` -> `loadConfig()` -> apply: `kit.setVolume(appCfg.codecVolume)`,
  `ledRing.setBrightness(appCfg.ledBrightness)`, touch thresholds,
  `player.setPath(appCfg.mainFile)`, `checkEggFile()`.
  `kit.setVolume` and `ledRing.setBrightness` are plain calls and may be made
  after `player.begin()`; the plan verifies this on hardware.
- **Touch thresholds:** `CapacitiveButton` fixes them at construction. Add
  `void setThresholds(uint32_t press, uint32_t release)` to
  `CapacitiveButton`; the button is still constructed with the defaults.
- `EGG_RESUMES_AFTER_PAUSE` changes from a preprocessor switch to a runtime
  `appCfg.eggResumesAfterPause` check.
- `eggFile`/`mainFile` strings are copied into fixed `char[96]` buffers in
  `Config` (no heap).

## Out of scope
Reloading while running, writing the config back, config for `CALIBRATE_TOUCH`
or pin numbers, any web/serial editing interface.

## Testing (compile + serial log on the board)
1. No `config.json`: boot log says defaults; behaviour identical to now.
2. Valid file changing several keys (e.g. `eggOddsPerSec` 3, `overlayGain`
   1.0, `ledBrightness` 20): log shows them; behaviour changes accordingly.
3. Broken JSON (e.g. missing brace): defaults, one parse-error line, boots.
4. Wrong type (`"fadeMs": "fast"`) and out-of-range (`"playVolume": 7`): those
   keys keep defaults and are named in the log; other keys still apply.
5. `touchRelease` >= `touchPress`: both revert to defaults.
6. `mainFile` pointing at a missing file: same behaviour as a missing main file
   today (no new crash); `eggFile` missing: egg disabled, as already specified.
7. Compile with `CALIBRATE_TOUCH` 1 still works.

## Changes after review
- A leading UTF-8 byte-order mark is skipped before parsing.
- `eggOddsPerSec` is capped at INT32_MAX.
- The touch cross rule reports both `touchPress` and `touchRelease`.
