# Easter-egg overlay sample: design

Date: 2026-10-15
Sketch: `testaudio_sp32s3_ai_smart_speaker_play_from_card.ino`

## Goal
While the main loop (`/sonif/provasample.mp3`) is playing, occasionally layer a
second, longer sample (`/sonif/voice.mp3`) on top of it, as a rare "easter egg".

## Behaviour (agreed)
- **Trigger:** while the pad is touched, the main sample is active and the
  overlay is idle, roll once per second. Odds `EGG_ODDS_PER_SEC = 600`
  (1 in 600, about once per 10 minutes of actual playing). Released time does
  not count. Odds are a single constant for easy tuning.
- **No self-overlap:** rolls only happen while the overlay is idle.
- **Fade/pause with main:** the overlay uses the same `currentVolume` fade.
  Releasing the pad fades and pauses both; the next touch resumes both from
  where they stopped (a half-played overlay continues, it does not restart).
- **Completion:** at end of file the overlay goes idle and rolling resumes.
- **Level:** `OVERLAY_GAIN` (default 1.0) sets its level relative to the main
  sample.
- File path: `EGG_FILE = "/sonif/voice.mp3"`.

## Architecture
**Option A (chosen):** second `MP3DecoderHelix` plus a second file reader
(overlay stream). Both decoders write to an `OutputMixer<int16_t>` whose
output is `kit` (I2S). The main `AudioPlayer` writes to mixer input 0, the
overlay to mixer input 1.

Known risk: `OutputMixer` can wait on an idle input. Mitigation, to be checked
on hardware first: feed silence to input 1 while idle, or switch the mixer
between 1 and 2 outputs.

**Fallback (Option B):** if the mixer stalls, decode both streams into own
buffers and sum them in `loop()` before writing to `kit`.

## State machine (overlay)
`EGG_IDLE -> EGG_PLAYING -> EGG_IDLE` (end of file). Pause/resume follows the
main sample's `FADE_OUT` completion and touch resume. Dice roll runs from
`loop()` using `millis()`, guarded by `touching && player.isActive() &&
eggState == EGG_IDLE`.

## Open items / assumptions
- Format of `voice.mp3` is assumed to match the main file (44.1 kHz stereo).
  Mixing mismatched rates would play at the wrong pitch. Verify on the card.
- Memory and CPU for two Helix decoders on the ESP32-S3 are assumed fine;
  confirm no audio dropouts on hardware.
- Mixer stall behaviour (above) is the first thing to prove.

## Testing (on hardware, no unit test framework in this sketch)
1. Temporarily set odds to 1 per second and confirm the overlay starts under
   the main loop and mixes cleanly.
2. Release the pad mid-overlay: both fade and pause; touch again: both resume.
3. Confirm the overlay never starts while already playing, and restarts rolling
   after it ends.
4. Restore `EGG_ODDS_PER_SEC = 600`.
5. Watch the serial log for decoder errors or underruns.
