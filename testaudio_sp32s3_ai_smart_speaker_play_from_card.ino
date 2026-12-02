/**
 * @file player-sdfat-audiokit.ino
 * @brief SDFAT Audio Player example for ESP32-S3-AI-Smart-Speaker.
 * Unfortunatly the SD cd pin is mapped to EXIO4 and not to a regular GPIO pin.
 * This requires the custom functions SdCsInit and SdCsWrite. Make sure that
 * SD_CHIP_SELECT_MODE is set to 1 in SdFatConfig.h.
 *
 * This makes sure that the SD is only active when it is actually used, so that
 * we can extend the battery life!
 *
 * Please note that this examples also works w/o the custom functions since the
 * AudioKit driver already configures the EXIO4 pin for SD use.
 *
 * Dependencies:
 * - https://github.com/pschatzmann/arduino-audio-tools
 * - https://github.com/pschatzmann/arduino-audio-driver
 * - https://github.com/greiman/SdFat
 *
 * @author Phil Schatzmann
 * @copyright GPLv3
 */

#include "AudioTools.h"
#include "AudioTools/AudioLibs/AudioBoardStream.h"
#include "AudioTools/Disk/AudioSourceSDFAT.h" // or AudioSourceIdxSDMMC.h
#include "AudioTools/AudioCodecs/CodecMP3Helix.h"
#include "CapacitiveButton.h" // vendored + patched for ESP32-S3, see CapacitiveButton.cpp
#include <Adafruit_NeoPixel.h>
#include "AppConfig.h"

const char *startFilePath = "/";
const char *ext = "mp3";
AudioSourceSDFAT source(startFilePath, ext, -1);
AudioBoardStream kit(ESP32S3AISmartSpeaker);
MP3DecoderHelix decoder; // or change to MP3DecoderMAD

enum FadeState
{
  FADE_IDLE,
  FADE_IN,
  FADE_OUT
};

// Tunable values; defaults come from AppConfig.h and may be overridden by
// /sonif/config.json (see loadConfig). Named appCfg because setup() already
// has a local `cfg` for the kit.
Config appCfg = defaultConfig();

// ---- Mixer: main loop on input 0, easter-egg overlay on input 1 ----
// One decoded MP3 frame is 1152 stereo int16 samples = 4608 bytes, so each
// input buffer must hold at least that plus headroom.
// A single copy() can decode several frames (Helix decodes every complete
// frame in what it was fed), so leave generous headroom.
const int MIXER_BUF_BYTES = 16384;
const int MP3_FRAME_BYTES = 4608;
// Bytes fed to the decoder per copy; small enough that one copy yields at
// most about one frame (valid for MP3 frames >= 256 bytes, i.e. >= 64 kbps).
const size_t COPY_BYTES = 256;
// setWeight() is normalised (weight / sum of weights). Input 1 sits at
// weight 0 while no overlay plays, so the main sample keeps its original
// level; it is ramped up when the overlay starts (see updateEggMix).
const uint32_t EGG_MIX_FADE_MS = 300;

OutputMixer<int16_t> mixer(kit, 2);

// Print adapter: forwards writes to one fixed mixer input (the mixer's own
// auto-index would otherwise expect strict 0,1,0,1 alternation).
class MixerInput : public Print
{
public:
  MixerInput(OutputMixer<int16_t> &m, int idx) : _m(m), _idx(idx) {}
  size_t write(uint8_t) override { return 0; }
  size_t write(const uint8_t *data, size_t len) override { return _m.write(_idx, data, len); }
  int availableForWrite() override { return _m.availableForWrite(_idx); }

private:
  OutputMixer<int16_t> &_m;
  int _idx;
};
MixerInput mixIn0(mixer, 0);
MixerInput mixIn1(mixer, 1);

// The 4th argument keeps kit's sample rate/channels in sync with the decoded
// file, as when the player wrote to kit directly.
AudioPlayer player(source, mixIn0, decoder, &kit);

// Silence in small chunks. (OutputMixer::writeSilence puts the whole run on
// the stack, which overflows the 8 KB loop-task stack for multi-KB gaps.)
void writeZeros(int idx, int bytes)
{
  static const uint8_t zeros[1024] = {0};
  bytes -= bytes % 4; // keep stereo int16 frames aligned
  while (bytes > 0)
  {
    int n = min(bytes, 1024);
    if (mixer.write(idx, zeros, n) != (size_t)n)
      return; // buffer full
    bytes -= n;
  }
}

// ---- Touch trigger: hold to play, release to pause (resumes from the same
// position on the next touch) ----
#define TOUCH_PIN 8 // T8, verified free (I2C/I2S here use GPIO10-16)

// STEP 1 (done): calibrated on hardware -- idle ~60000, touch >100000.
#define CALIBRATE_TOUCH 0

// Picked with hysteresis margin on both sides of the measured clusters
// (idle ~60000, touch >100000): releaseThreshold sits ~13000 above idle,
// pressThreshold sits comfortably below the touch reading. Re-run Step 1
// (CALIBRATE_TOUCH=1) and adjust touchPress/touchRelease in /sonif/config.json
// (defaults: CFG_DEF_TOUCH_* in AppConfig.h) if presses feel unreliable.
#if !CALIBRATE_TOUCH
CapacitiveButton touchBtn(TOUCH_PIN, CFG_DEF_TOUCH_PRESS, CFG_DEF_TOUCH_RELEASE);
#endif
// True while the user has paused playback, so the end-of-file auto-loop
// below (which also sees isActive()==false) doesn't restart the file
// instead of staying paused.
bool paused = false;

// ---- Volume fade on play/pause ----
// AudioPlayer has its own auto-fade (Fade.h), but it's fixed at the length
// of one copy buffer (~6ms at 1024 bytes/44100Hz stereo) -- too short to
// hear as a fade, which is why play/pause sounded abrupt. This ramps
// player.setVolume() over appCfg.fadeMs instead, independent of buffer size.

FadeState fadeState = FADE_IDLE;
float currentVolume = 0.0f; // tracks where the ramp actually is right now
float fadeFromVolume = 0.0f;
uint32_t fadeStartMs = 0;

void beginFade(FadeState dir)
{
  fadeState = dir;
  fadeStartMs = millis();
  fadeFromVolume = currentVolume; // ramp from wherever we actually are, so
                                  // a re-touch mid-fade reverses smoothly
                                  // instead of jumping
}

void updateFade()
{
  if (fadeState == FADE_IDLE)
    return;
  float t = (millis() - fadeStartMs) / (float)appCfg.fadeMs;
  bool done = (t >= 1.0f);
  if (done)
    t = 1.0f;
  float target = (fadeState == FADE_IN) ? appCfg.playVolume : 0.0f;
  currentVolume = fadeFromVolume + (target - fadeFromVolume) * t;
  player.setVolume(currentVolume);
  if (done)
  {
    // Only stop feeding I2S once the fade-OUT has actually reached silence --
    // pausing before then is exactly the abrupt cut this was meant to fix.
    if (fadeState == FADE_OUT)
      player.setActive(false);
    fadeState = FADE_IDLE;
  }
}

// ---- RGB LED ring: white while playing, brightness synced to the same fade ----
// This board's "LED" pin (GPIO38) is actually a 7-LED WS2812B ring driven
// over the WS2812 protocol, not a plain on/off GPIO -- confirmed against the
// board's own documentation (the driver only ever calls pinMode(38, OUTPUT),
// never digitalWrite, so NeoPixel can own the pin without conflict).
#define LED_PIN 38
#define LED_COUNT 7
Adafruit_NeoPixel ledRing(LED_COUNT, LED_PIN, NEO_GRB + NEO_KHZ800);

void updateLed()
{
  static uint32_t lastUpdate = 0;
  if (millis() - lastUpdate < 20)
    return; // ~50Hz refresh is plenty for a fade
  lastUpdate = millis();

  uint8_t level = (uint8_t)(255.0f * (currentVolume / appCfg.playVolume));
  uint32_t white = ledRing.Color(level, level, level);
  for (int i = 0; i < LED_COUNT; i++)
    ledRing.setPixelColor(i, white);
  ledRing.show();
}

// ---- Easter-egg overlay: /sonif/voice.mp3 on mixer input 1 ----
// appCfg.overlayGain multiplies the shared fade volume for the overlay (main
// sample = 1.0). The volume curve has a knee at 0.5 (playVolume * gain), so the
// step is steep: 1.5 ~ +3.5 dB, 1.67 ~ +4.4 dB, 1.8 ~ +9 dB, 2.0 ~ +13 dB over 1.0.

enum EggState
{
  EGG_IDLE,
  EGG_PLAYING
};
EggState eggState = EGG_IDLE;

File32 eggFile;
VolumeStream eggVol(mixIn1);
EncodedAudioStream eggDec(&eggVol, new MP3DecoderHelix());
StreamCopy eggCopy(eggDec, eggFile, COPY_BYTES);

// Set false at boot (checkEggFile) or on the first failed open. While false
// the overlay is completely inert: no dice rolls, no SD access, no log spam,
// and the main loop is unaffected.
bool eggEnabled = true;

// Call once after player.begin() has mounted the SD card.
void checkEggFile()
{
  File32 f = source.getAudioFs().open(appCfg.eggFile, O_RDONLY);
  if (!f)
  {
    eggEnabled = false;
    Serial.printf("[EGG] %s not found -> easter egg disabled\n", appCfg.eggFile);
    return;
  }
  f.close();
  Serial.printf("[EGG] %s found, easter egg enabled\n", appCfg.eggFile);
}

// Linear gain the main sample is ducked to while the voice plays.
float duckGain() { return powf(10.0f, -appCfg.duckDb / 20.0f); }

// Same fade as the main sample: currentVolume tracks the shared fade.
void updateEggVolume()
{
  // The mixer normalises, so a deeper duck also raises the voice's share
  // (1 - duckGain instead of 0.5). Compensate so overlayGain keeps meaning
  // "voice level" whatever duckDb is.
  float shareComp = 0.5f / (1.0f - duckGain());
  eggVol.setVolume(constrain(currentVolume * appCfg.overlayGain * shareComp, 0.0f, 1.0f));
}

// Mixer weight of input 1: 0 while idle, ramped to 1 while the overlay plays
// (the main sample is then ducked by duckDb), and back down afterwards.
float eggMixLevel = 0.0f;
void updateEggMix()
{
  static uint32_t lastMs = 0;
  uint32_t now = millis();
  float step = (now - lastMs) / (float)EGG_MIX_FADE_MS;
  lastMs = now;
  float target = (eggState == EGG_PLAYING) ? 1.0f : 0.0f;
  if (eggMixLevel == target)
    return;
  if (eggMixLevel < target)
    eggMixLevel = min(target, eggMixLevel + step);
  else
    eggMixLevel = max(target, eggMixLevel - step);
  // Main stays at weight 1, so its level is 1 / (1 + w1); w1 = (1-g)/g gives g.
  float g = duckGain();
  mixer.setWeight(1, eggMixLevel * (1.0f - g) / g);
}

// Last time the main decoder actually delivered PCM; used to notice the
// ~500 ms gap at end-of-file while the player is still "active".
uint32_t lastMainDataMs = 0;

bool startEgg()
{
  if (!eggEnabled)
    return false;
  eggFile = source.getAudioFs().open(appCfg.eggFile, O_RDONLY);
  if (!eggFile)
  {
    // File vanished or card glitch after boot: disable instead of retrying
    Serial.printf("[EGG] cannot open %s -> easter egg disabled\n", appCfg.eggFile);
    eggEnabled = false;
    return false;
  }
  auto info = kit.audioInfo(); // assumed identical to the main file (spec)
  eggVol.begin(info);
  eggDec.begin(info);
  eggCopy.begin(eggDec, eggFile);
  eggState = EGG_PLAYING;
  Serial.println("[EGG] start");
  return true;
}

void stopEgg()
{
  eggDec.end();
  eggVol.end();
  eggFile.close();
  eggState = EGG_IDLE;
  Serial.println("[EGG] done");
}

// Pad released: the overlay does not resume later. Drop whatever it already
// pushed into the mixer and silence its input at once, so nothing stale
// plays on the next touch. Whether it ever returns is up to rollEgg().
void abortEgg()
{
  stopEgg();
  BaseBuffer<int16_t> *b = mixer.getBuffer(1);
  if (b != nullptr)
    b->clear();
  eggMixLevel = 0.0f;
  mixer.setWeight(1, 0.0f);
}

// Called every loop pass. Decodes overlay data only while the main sample is
// actually running. Keeps input 1 at least as full
// as input 0 so the mixer never has to splice silence into the overlay, and
// keeps going while the main sample is stalled (end-of-file gap).
void serviceEgg()
{
  if (eggState != EGG_PLAYING)
    return;
  if (!player.isActive())
    return; // main paused (EOF gap): hold the overlay
  updateEggVolume();
  bool mainStalled = millis() - lastMainDataMs > 80;
  for (int n = 0; n < 4; n++)
  {
    if (eggFile.available() == 0)
    { // all file data consumed
      stopEgg();
      return;
    }
    if (mixer.availableForWrite(1) < MP3_FRAME_BYTES)
      return;
    if (!mainStalled && mixer.available(1) >= mixer.available(0))
      return;
    eggCopy.copy();
  }
}

// The mixer emits min(available) over all inputs, so an idle input 1 would
// block input 0: while no overlay plays, top input 1 up with silence. While
// one plays and the main sample is stalled, pad input 0 instead so the
// overlay keeps flowing. Then flush.
void pumpMixer()
{
  int a0 = mixer.available(0), a1 = mixer.available(1);
  if (eggState == EGG_IDLE)
  {
    if (a0 > a1)
      writeZeros(1, a0 - a1);
  }
  else if (a1 > a0 && player.isActive() && millis() - lastMainDataMs > 80)
  {
    writeZeros(0, a1 - a0);
  }
  mixer.flushMixer();
}

// 1 in appCfg.eggOddsPerSec, rolled once per second of actual playing
// (about once per 10 minutes at the default 600).

// Roll the dice once a second, only while touching, the main sample is
// running and no overlay is playing (so it can never overlap itself).
void rollEgg(bool touching)
{
  static uint32_t lastRoll = 0;
  if (!eggEnabled || !touching || eggState != EGG_IDLE || !player.isActive())
  {
    lastRoll = millis(); // time not playing does not count
    return;
  }
  if (millis() - lastRoll < 1000)
    return;
  lastRoll += 1000;
  if (random(appCfg.eggOddsPerSec) == 0)
    startEgg();
}

#define CONFIG_PATH "/sonif/config.json"

void cfgReject(const char *key)
{
  Serial.printf("[CFG] bad value for \"%s\", using default\n", key);
}

// Call once after player.begin() has mounted the SD card. Never fails the
// boot: on any problem the defaults in appCfg stay as they are.
void loadConfig()
{
  File32 f = source.getAudioFs().open(CONFIG_PATH, O_RDONLY);
  if (!f)
  {
    Serial.println("[CFG] " CONFIG_PATH " not found, using defaults");
    return;
  }
  static char buf[CONFIG_MAX_BYTES + 1];
  int n = f.read(buf, sizeof(buf));
  f.close();
  ConfigResult r = (n < 0) ? CFG_PARSE_ERROR : applyConfigJson(appCfg, buf, (size_t)n, cfgReject);
  if (r == CFG_TOO_LARGE)
    Serial.println("[CFG] file larger than 2048 bytes, using defaults");
  else if (r == CFG_PARSE_ERROR)
    Serial.println("[CFG] could not parse JSON, using defaults");
  else
    Serial.println("[CFG] " CONFIG_PATH " loaded");
  Serial.printf("[CFG] main=%s egg=%s odds=1/%lu gain=%.2f duck=%.1fdB resume=%d vol=%.2f fade=%lums touch=%lu/%lu led=%u codec=%.2f\n",
                appCfg.mainFile, appCfg.eggFile, (unsigned long)appCfg.eggOddsPerSec, appCfg.overlayGain, appCfg.duckDb,
                appCfg.eggResumesAfterPause, appCfg.playVolume, (unsigned long)appCfg.fadeMs,
                (unsigned long)appCfg.touchPress, (unsigned long)appCfg.touchRelease,
                appCfg.ledBrightness, appCfg.codecVolume);
}

// SDFAT: do nothing: pins are setup by the baord driver
// void sdCsInit(SdCsPin_t pin) {}

// // SDFAT: activate/deactivate the CS pin
// void sdCsWrite(SdCsPin_t pin, bool level) {
//   kit.digitalWrite(EXIO4, level);
// }

void setup()
{
  Serial.begin(115200);
  randomSeed(esp_random()); // hardware RNG, so each boot differs
  delay(2000);
  // Info level logs every single StreamCopy::copy() call (StreamCopy.h:185)
  // -- ~170 lines/sec at this buffer size/sample rate. Warning keeps real
  // problems (sd.begin failed, decoder errors) visible without the flood.
  AudioToolsLogger.begin(Serial, AudioToolsLogLevel::Warning);

  // setup output
  auto cfg = kit.defaultConfig(TX_MODE);
  // cfg.sdmmc_active = false;
  cfg.sd_active = true;
  kit.begin(cfg);
  kit.setVolume(appCfg.codecVolume);
  mixer.begin(MIXER_BUF_BYTES);
  mixer.setWeight(1, 0.0f); // overlay input silent until an egg plays

  // The board driver never asserts the SD chip select on its own:
  // AudioDriver::begin() sets sd_active from the config and then calls
  // setSDMMCActive(), which clears sd_active unconditionally
  // (DriverDeviceInfo.h:245-246). Since the source is constructed with
  // chipSelect = -1, SdFat does not drive a CS either, so sd.begin() fails.
  // Asserting EXIO4 LOW here selects the card for the whole session.
  // (LOW verified on hardware; the "activate SD CS" comment at
  // ESP32S3AISmartSpeaker.h:95, which writes true, is wrong.)
  PinsESP32S3AISmartSpeaker.getTCA9555().digitalWrite(EXIO4, LOW);

  ledRing.begin();
  ledRing.setBrightness(appCfg.ledBrightness); // cap current draw; 7 LEDs at full white can pull ~400mA
  ledRing.clear();
  ledRing.show();

  // setup player: must be after
  player.begin();
  player.setVolume(0.0f); // silent until the first touch fades it in

  // Must come after begin(): begin() copies autonext from the source, where
  // AudioSourceSDFAT::isAutoNext() returns true. With autonext off the player
  // simply goes inactive at end of file and loop() restarts it.
  player.setAutoNext(false);

  // The card is mounted now: read the settings and apply the ones that were
  // set with defaults earlier in setup().
  loadConfig();
  kit.setVolume(appCfg.codecVolume);
  ledRing.setBrightness(appCfg.ledBrightness);
#if !CALIBRATE_TOUCH
  touchBtn.setThresholds(appCfg.touchPress, appCfg.touchRelease);
#endif

  // select file with setPath() or setIndex()
  player.setPath(appCfg.mainFile);
  // player.setIndex(0); // 2nd file

  checkEggFile();

#if CALIBRATE_TOUCH
  Serial.println();
  Serial.printf("[TOUCH CALIBRATION] pin GPIO%d (T%d)\n", TOUCH_PIN, TOUCH_PIN);
  Serial.println("[TOUCH CALIBRATION] keep your finger OFF the pad...");
  delay(1500);
  {
    uint32_t acc = 0;
    uint16_t n = 0;
    unsigned long endAt = millis() + 1000;
    while (millis() < endAt)
    {
      acc += touchRead(TOUCH_PIN);
      n++;
      delay(2);
    }
    Serial.printf("[TOUCH CALIBRATION] idle avg  = %lu\n", (unsigned long)(acc / (n ? n : 1)));
  }
  Serial.println("[TOUCH CALIBRATION] now TOUCH and HOLD the pad...");
  delay(1500);
  {
    uint32_t acc = 0;
    uint16_t n = 0;
    unsigned long endAt = millis() + 1000;
    while (millis() < endAt)
    {
      acc += touchRead(TOUCH_PIN);
      n++;
      delay(2);
    }
    Serial.printf("[TOUCH CALIBRATION] touch avg = %lu\n", (unsigned long)(acc / (n ? n : 1)));
  }
  Serial.println("[TOUCH CALIBRATION] pick touchPress closer to touch avg,");
  Serial.println("[TOUCH CALIBRATION] touchRelease closer to idle avg, with a");
  Serial.println("[TOUCH CALIBRATION] gap between them. Then set CALIBRATE_TOUCH to 0,");
  Serial.println("[TOUCH CALIBRATION] put both in /sonif/config.json (touchPress, touchRelease) and reboot.");
  Serial.println("[TOUCH CALIBRATION] live raw value follows, for a sanity check:");
#endif
}

void loop()
{
#if CALIBRATE_TOUCH
  static uint32_t lastPrint = 0;
  if (millis() - lastPrint > 300)
  {
    lastPrint = millis();
    Serial.printf("[TOUCH CALIBRATION] live raw = %u\n", touchRead(TOUCH_PIN));
  }
#else
  touchBtn.update();
  ButtonState touchState = touchBtn.getState();
  bool touching = (touchState == BUTTON_PRESSED || touchState == BUTTON_HELD);

  if (touching)
  {
    if (!player.isActive())
    {
      player.setActive(true); // resume exactly where it paused
      Serial.println("[TOUCH] play (fade in)");
    }
    if (fadeState != FADE_IN)
      beginFade(FADE_IN);
    paused = false;
  }
  else
  {
    if (player.isActive() && fadeState != FADE_OUT)
    {
      Serial.println("[TOUCH] pause (fade out)");
      beginFade(FADE_OUT);
    }
    paused = true;
  }
  updateFade();
  updateLed();

  // The fade-out has reached silence and the main sample is paused: unless
  // appCfg.eggResumesAfterPause is set, the overlay stops for good (only the
  // main sample resumes on the next touch).
  if (!appCfg.eggResumesAfterPause && eggState == EGG_PLAYING && !touching && !player.isActive())
    abortEgg();
  rollEgg(touching);
#endif

  // Only decode when input 0 can take a whole frame; otherwise the mixer
  // drops the write ("Available Buffer too small") and the audio glitches.
  if (mixer.availableForWrite(0) >= MP3_FRAME_BYTES)
  {
    int before = mixer.available(0);
    player.copy(COPY_BYTES);
    if (mixer.available(0) > before)
      lastMainDataMs = millis();
  }
  serviceEgg();
  updateEggMix();
  pumpMixer();

  // End of file: reopen it from the start. The player drops out of the active
  // state ~500ms after the last data (AudioSource::timeout_auto_next_value).
  // Guarded by `paused` so a user-initiated pause isn't mistaken for EOF.
  if (!paused && !player.isActive())
  {
    player.setPath(appCfg.mainFile);
  }
}