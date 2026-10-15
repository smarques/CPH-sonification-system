# Easter-Egg Overlay Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Rarely layer `/sonif/voice.mp3` over the main loop while the pad is touched, fading and pausing with it.

**Architecture:** Both streams are written into one `OutputMixer<int16_t>` whose output is `kit`. The main `AudioPlayer` writes to mixer input 0. The overlay is a hand-driven chain (SD file -> `StreamCopy` -> `EncodedAudioStream`/`MP3DecoderHelix` -> `VolumeStream` -> mixer input 1), opened through the main source's own SdFat object (`source.getAudioFs()`), so there is only one SdFat instance on the card. Because the mixer only emits as many samples as the *emptiest* input holds, input 1 is fed silence whenever the overlay is idle.

**Tech Stack:** arduino-audio-tools 1.2.6 (`OutputMixer`, `VolumeStream`, `EncodedAudioStream`, `StreamCopy`), SdFat, ESP32-S3 Arduino core.

**Spec:** `docs/superpowers/specs/2026-10-15-easter-egg-overlay-design.md`

## Global Constraints
- Only file changed: `testaudio_sp32s3_ai_smart_speaker_play_from_card.ino`.
- Overlay file: `/sonif/voice.mp3`. Odds: `EGG_ODDS_PER_SEC = 600` (1 in 600 per second of actual playing).
- Overlay never overlaps itself; it fades and pauses with the main sample and resumes from where it stopped.
- `OutputMixer::setWeight` is normalised (`weight / total_weights`): with weights 1,1 every input is scaled by 0.5. Compensate with `MIX_MAKEUP` (see Task 1).
- Existing behaviour (touch hysteresis, 150 ms fade, LED ring, EOF loop restart) must not change.
- No unit-test framework exists for this sketch. "Tests" are: the sketch compiles (IDE Verify, or `arduino-cli compile` with the board and options selected in the IDE), plus serial-log and listening checks on the board. The SD card must contain `/sonif/provasample.mp3` and `/sonif/voice.mp3`.

## Review Focus
- `/sonif/voice.mp3` missing or unreadable: checked once at boot (`checkEggFile`) and again on every open; the feature disables itself, logs once, and the main loop is untouched (Task 2 Step 1/1b, tested in Task 3 Step 4 item 4).
- Pad released while the overlay is playing, then touched again: overlay resumes mid-file, no restart, no click.
- Rapid touch/release toggling: no stall, no dice roll while not touching.
- Main loop reaches EOF and restarts (`player.setPath`) while the overlay is playing: overlay unaffected.
- Mixer buffer full or empty (stall): audio keeps flowing, no repeated "Available Buffer too small" warnings.
- Overlay ends while the main sample is paused or mid-fade: goes idle cleanly, next touch plays main only.

---

### Task 1: Route the main player through an OutputMixer (no overlay yet)

**Files:**
- Modify: `testaudio_sp32s3_ai_smart_speaker_play_from_card.ino` (includes, globals before `AudioPlayer`, `setup()`, `loop()`)

**Interfaces:**
- Produces: `mixer` (`OutputMixer<int16_t>`), `MixerInput` adapter class, constant `MIXER_BUF_BYTES`, function `void pumpMixer()` that feeds silence to input 1 and flushes. Tasks 2 and 3 rely on these names.

- [ ] **Step 1: Add the mixer plumbing above `AudioPlayer player(...)`**

Replace
```cpp
AudioBoardStream kit(ESP32S3AISmartSpeaker);
MP3DecoderHelix decoder;  // or change to MP3DecoderMAD
AudioPlayer player(source, kit, decoder);
```
with
```cpp
AudioBoardStream kit(ESP32S3AISmartSpeaker);
MP3DecoderHelix decoder;  // or change to MP3DecoderMAD

// ---- Mixer: main loop on input 0, easter-egg overlay on input 1 ----
// One decoded MP3 frame is 1152 stereo int16 samples = 4608 bytes, so each
// input buffer must hold at least that plus headroom.
const int MIXER_BUF_BYTES = 8192;
const int MP3_FRAME_BYTES = 4608;
// setWeight() is normalised, so two inputs at weight 1 halve the level.
// Doubling the player volume cancels that for the main sample.
const float MIX_MAKEUP = 2.0f;

OutputMixer<int16_t> mixer(kit, 2);

// Print adapter: forwards writes to one fixed mixer input (the mixer's own
// auto-index would otherwise expect strict 0,1,0,1 alternation).
class MixerInput : public Print {
 public:
  MixerInput(OutputMixer<int16_t>& m, int idx) : _m(m), _idx(idx) {}
  size_t write(uint8_t) override { return 0; }
  size_t write(const uint8_t* data, size_t len) override { return _m.write(_idx, data, len); }
  int availableForWrite() override { return _m.availableForWrite(_idx); }
 private:
  OutputMixer<int16_t>& _m;
  int _idx;
};
MixerInput mixIn0(mixer, 0);
MixerInput mixIn1(mixer, 1);

AudioPlayer player(source, mixIn0, decoder);

// The mixer emits min(available) over all inputs, so an idle input 1 would
// block input 0. Top input 1 up with silence to match input 0, then flush.
void pumpMixer() {
  int gap = mixer.available(0) - mixer.available(1);
  gap -= gap % 4;  // keep stereo int16 frames aligned
  if (gap > 0) mixer.writeSilence(1, gap);
  mixer.flushMixer();
}
```

Note: this only works while overlay data is *never* ahead of input 0; Task 2 keeps input 1 from running ahead by only decoding overlay when input 1 has less data than input 0.

- [ ] **Step 2: Start the mixer in `setup()`**

After `kit.setVolume(0.8);` add:
```cpp
  mixer.begin(MIXER_BUF_BYTES);
```

- [ ] **Step 3: Apply `MIX_MAKEUP` to the main volume**

In `updateFade()` change
```cpp
  player.setVolume(currentVolume);
```
to
```cpp
  player.setVolume(constrain(currentVolume * MIX_MAKEUP, 0.0f, 1.0f));
```
and leave `PLAY_VOLUME` (0.3) unchanged so `updateLed()` still scales correctly.

- [ ] **Step 4: Guard and pump in `loop()`**

Replace the single line `player.copy();` with
```cpp
  // Only decode when input 0 can take a whole frame; otherwise the mixer
  // drops the write ("Available Buffer too small") and the audio glitches.
  if (mixer.availableForWrite(0) >= MP3_FRAME_BYTES) player.copy();
  pumpMixer();
```

- [ ] **Step 5: Verify build and behaviour**

Run: IDE Verify (or `arduino-cli compile` with the IDE's board settings).
Expected: compiles with no errors.

Upload and test on the board: touching the pad plays `provasample.mp3` at the same loudness as before, fades in/out on touch/release, loop restarts at EOF, serial shows no repeated warnings.
If audio is silent or stutters: this is the mixer-stall risk from the spec. Stop, report what the serial log shows, and switch to the spec's fallback (Option B) before continuing.

- [ ] **Step 6: Commit**

```bash
git add testaudio_sp32s3_ai_smart_speaker_play_from_card.ino
git commit -m "refactor: route main player through OutputMixer"
```

---

### Task 2: Overlay stream, driven by a temporary debug trigger

**Files:**
- Modify: `testaudio_sp32s3_ai_smart_speaker_play_from_card.ino` (includes, globals, `setup()`, `loop()`)

**Interfaces:**
- Consumes: `mixer`, `mixIn1`, `MP3_FRAME_BYTES`, `pumpMixer()` from Task 1.
- Produces: `enum EggState { EGG_IDLE, EGG_PLAYING }`, `EggState eggState`, `bool startEgg()`, `void stopEgg()`, `void serviceEgg()` (called every loop pass, copies overlay data when allowed), `void updateEggVolume()`. Task 3 relies on these names.

- [ ] **Step 1: Add globals after `pumpMixer()`**

```cpp
// ---- Easter-egg overlay: /sonif/voice.mp3 on mixer input 1 ----
const char* EGG_FILE = "/sonif/voice.mp3";
const float OVERLAY_GAIN = 1.0f;  // level relative to the main sample

enum EggState { EGG_IDLE, EGG_PLAYING };
EggState eggState = EGG_IDLE;

File32 eggFile;
VolumeStream eggVol(mixIn1);
EncodedAudioStream eggDec(&eggVol, new MP3DecoderHelix());
StreamCopy eggCopy(eggDec, eggFile, 1024);

// Same level as the main sample: currentVolume tracks the shared fade, and
// MIX_MAKEUP cancels the mixer's 0.5 scaling just like for the main player.
void updateEggVolume() {
  eggVol.setVolume(constrain(currentVolume * OVERLAY_GAIN * MIX_MAKEUP, 0.0f, 1.0f));
}

// Set false at boot (checkEggFile) or on the first failed open. While false
// the overlay is completely inert: no dice rolls, no SD access, no log spam,
// and the main loop is unaffected.
bool eggEnabled = true;

// Call once in setup(), after player.begin() has mounted the SD card.
void checkEggFile() {
  File32 f = source.getAudioFs().open(EGG_FILE, O_RDONLY);
  if (!f) {
    eggEnabled = false;
    Serial.printf("[EGG] %s not found -> easter egg disabled\n", EGG_FILE);
    return;
  }
  f.close();
  Serial.printf("[EGG] %s found, easter egg enabled\n", EGG_FILE);
}

bool startEgg() {
  if (!eggEnabled) return false;
  eggFile = source.getAudioFs().open(EGG_FILE, O_RDONLY);
  if (!eggFile) {
    // File vanished or card glitch after boot: disable instead of retrying
    Serial.printf("[EGG] cannot open %s -> easter egg disabled\n", EGG_FILE);
    eggEnabled = false;
    return false;
  }
  auto info = kit.audioInfo();  // assumed identical to the main file (spec)
  eggVol.begin(info);
  eggDec.begin(info);
  eggCopy.begin(eggDec, eggFile);
  eggState = EGG_PLAYING;
  Serial.println("[EGG] start");
  return true;
}

void stopEgg() {
  eggDec.end();
  eggVol.end();
  eggFile.close();
  eggState = EGG_IDLE;
  Serial.println("[EGG] done");
}

// Called every loop pass. Decodes overlay data only while the main sample is
// actually running (so both pause together), and only while input 1 is not
// ahead of input 0 and has room for a full frame.
void serviceEgg() {
  if (eggState != EGG_PLAYING) return;
  if (!player.isActive()) return;  // paused: freeze the overlay in place
  updateEggVolume();
  if (eggFile.available() == 0) {
    // all file data consumed; let the decoder flush its last frame, then end
    if (mixer.available(1) <= mixer.available(0)) stopEgg();
    return;
  }
  if (mixer.availableForWrite(1) >= MP3_FRAME_BYTES &&
      mixer.available(1) <= mixer.available(0)) {
    eggCopy.copy();
  }
}
```

If `kit.audioInfo()`, `File32` or `VolumeStream` do not compile as written, check the library headers (`~/Documents/Arduino/libraries/arduino-audio-tools/src`) for the exact names and fix them here; do not change the architecture.

- [ ] **Step 1b: Check the file once in `setup()`**

After `player.setPath(loopFile);` add:
```cpp
  checkEggFile();
```
If `source.getAudioFs()` is not usable yet at that point (SD not mounted), move the call to the first pass of `loop()` guarded by a `static bool checked`.

- [ ] **Step 2: Add a temporary debug trigger in `loop()`**

Just before `player.copy()` block insert:
```cpp
  // TEMPORARY (removed in Task 3): start the overlay 5 s after touch begins
  static uint32_t dbgTouchStart = 0;
  if (touching && dbgTouchStart == 0) dbgTouchStart = millis();
  if (!touching) dbgTouchStart = 0;
  if (touching && eggState == EGG_IDLE && dbgTouchStart && millis() - dbgTouchStart > 5000) {
    startEgg();
    dbgTouchStart = millis() + 600000UL;  // do not retrigger
  }
```
`touching` is declared inside `#if !CALIBRATE_TOUCH`; keep the block inside that same `#else` branch of `loop()`.

- [ ] **Step 3: Service the overlay each pass**

Between the guarded `player.copy()` and `pumpMixer();` add:
```cpp
  serviceEgg();
```

- [ ] **Step 4: Verify build and behaviour**

Expected: compiles. On the board, touch and hold: after 5 s the log shows `[EGG] start`, you hear `voice.mp3` over the loop at a sensible level, and the log shows `[EGG] done` at its end with the main loop still playing normally. Release mid-overlay: both fade out. Touch again: both resume from where they were. If `voice.mp3` plays at the wrong pitch or speed, its sample rate does not match the main file: tell the user, who must re-export it at 44.1 kHz stereo.

- [ ] **Step 5: Commit**

```bash
git add testaudio_sp32s3_ai_smart_speaker_play_from_card.ino
git commit -m "feat: add mixed easter-egg overlay stream with debug trigger"
```

---

### Task 3: Random trigger, replace the debug trigger

**Files:**
- Modify: `testaudio_sp32s3_ai_smart_speaker_play_from_card.ino` (constants, `loop()`)

**Interfaces:**
- Consumes: `eggState`, `startEgg()`, `EGG_IDLE` from Task 2.
- Produces: `EGG_ODDS_PER_SEC`, `void rollEgg(bool touching)`.

- [ ] **Step 1: Add the odds constant and roll function after `serviceEgg()`**

```cpp
// 1 in EGG_ODDS_PER_SEC, rolled once per second of actual playing
// (about once per 10 minutes at 600). Lower for testing, restore to 600.
#define EGG_ODDS_PER_SEC 600

// Roll the dice once a second, only while touching, the main sample is
// running and no overlay is playing (so it can never overlap itself).
void rollEgg(bool touching) {
  static uint32_t lastRoll = 0;
  if (!eggEnabled || !touching || eggState != EGG_IDLE || !player.isActive()) {
    lastRoll = millis();  // time not playing does not count
    return;
  }
  if (millis() - lastRoll < 1000) return;
  lastRoll += 1000;
  if (random(EGG_ODDS_PER_SEC) == 0) startEgg();
}
```

- [ ] **Step 2: Seed the generator in `setup()`**

After `Serial.begin(115200);` add `randomSeed(esp_random());` (the ESP32 hardware RNG, so each boot differs).

- [ ] **Step 3: Replace the debug trigger in `loop()`**

Delete the whole `// TEMPORARY ...` block added in Task 2 Step 2 and put
```cpp
  rollEgg(touching);
```
in its place.

- [ ] **Step 4: Test with high odds**

Temporarily set `#define EGG_ODDS_PER_SEC 3`, upload. Check on the board:
1. While touching, the overlay starts within a few seconds, never while one is already playing (log shows `start`/`done` strictly alternating).
2. Releasing the pad stops the rolls: with the pad untouched, no `[EGG] start` ever appears.
3. Release mid-overlay then touch again: it resumes mid-file.
4. Missing file: rename `/sonif/voice.mp3` on the card and reboot. Boot log shows `[EGG] ... not found -> easter egg disabled` exactly once; touching, fades, LED ring and EOF loop restart all behave exactly as before; no further `[EGG]` lines and no mixer warnings appear even after minutes of playing with odds still at 3. Then restore the file, reboot, and confirm `found, easter egg enabled`.
4b. File vanishes mid-session: with the egg enabled, pull the file name away only if practical (otherwise skip); the first failed open must log `cannot open ... disabled` once and never again.
5. Leave it running through at least one main-loop EOF restart while an overlay plays: no glitch in the overlay.

- [ ] **Step 5: Restore the real odds and finish**

Set `#define EGG_ODDS_PER_SEC 600`, upload once more to confirm it compiles and the main loop is unchanged, then:

```bash
git add testaudio_sp32s3_ai_smart_speaker_play_from_card.ino
git commit -m "feat: random easter-egg trigger, 1 in 600 per second of playing"
```
