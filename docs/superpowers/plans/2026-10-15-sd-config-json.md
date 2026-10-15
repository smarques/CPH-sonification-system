# SD-Card JSON Configuration Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Read tuning values from `/sonif/config.json` on the SD card at boot, falling back to today's defaults for anything missing or invalid.

**Architecture:** A new header `AppConfig.h` holds the `Config` struct, the defaults and a pure function `applyConfigJson()` (ArduinoJson only, no hardware), so it is unit-tested on the Mac with `g++`. The sketch owns one global `Config appCfg`, loads the file right after `player.begin()` mounts the card, then applies the values that used to be fixed earlier in `setup()`.

**Tech Stack:** ArduinoJson 7.4.3 (installed in `~/Documents/Arduino/libraries/ArduinoJson`), g++ for host tests, `arduino-cli` for compile checks.

**Spec:** `docs/superpowers/specs/2026-10-15-sd-config-json-design.md`

## Global Constraints
- Config file: `/sonif/config.json`, read once at boot, 2048 bytes maximum.
- Keys and defaults (exactly): `mainFile` "/sonif/provasample.mp3", `eggFile` "/sonif/voice.mp3", `eggOddsPerSec` 600, `overlayGain` 1.5, `eggResumesAfterPause` false, `playVolume` 0.3, `fadeMs` 150, `touchPress` 87000, `touchRelease` 73000, `ledBrightness` 60, `codecVolume` 0.8.
- Ranges: eggOddsPerSec integer >= 1; overlayGain 0 < x <= 3; playVolume 0 < x <= 1; fadeMs integer >= 1; touchPress integer > touchRelease; touchRelease integer >= 1; ledBrightness integer 0..255; codecVolume 0..1; file paths non-empty strings shorter than 96 characters.
- Missing key, wrong type or out-of-range value: keep the default and report the key name. Missing file, unparseable JSON or oversize file: all defaults, one log line, never crash or block boot.
- If `touchRelease >= touchPress` after parsing, both revert to defaults.
- The global struct is named `appCfg` (not `cfg`: `setup()` already has a local `cfg` for the kit).
- `CALIBRATE_TOUCH` stays a compile-time switch and must still compile with value 1.
- Behaviour with no config file must be identical to the current sketch.
- Compile command used for every check: `arduino-cli compile --fqbn esp32:esp32:esp32s3:PSRAM=opi --build-path <scratch>/build .` from the sketch folder.

## Review Focus
- File exists but is empty, whitespace only, or a JSON array/number instead of an object: defaults, parse-error line, boot continues (Task 1 tests).
- Numbers written as strings (`"fadeMs": "fast"`), floats where integers are expected (`"fadeMs": 1.5`), negative numbers for unsigned keys: rejected, default kept (Task 1 tests).
- Path longer than the 95-character buffer or an empty path: rejected, default kept (Task 1 tests).
- Only one of `touchPress`/`touchRelease` given so that the pair becomes inverted (e.g. `"touchPress": 50000` alone): both revert to defaults (Task 1 test).
- `mainFile` pointing at a file that does not exist: behaves as a missing main file does today (no new crash) (Task 2 hardware check).
- Config applied in the right order: codec volume and LED brightness take effect after the card is read, touch uses the configured thresholds, `CALIBRATE_TOUCH` 1 still compiles (Task 2).

---

### Task 1: `AppConfig.h` with host-side tests

**Files:**
- Create: `AppConfig.h`
- Create: `tests/test_config.cpp`

**Interfaces:**
- Produces (Task 2 relies on these exact names):
  - `struct Config { char mainFile[96]; char eggFile[96]; uint32_t eggOddsPerSec; float overlayGain; bool eggResumesAfterPause; float playVolume; uint32_t fadeMs; uint32_t touchPress; uint32_t touchRelease; uint8_t ledBrightness; float codecVolume; };`
  - `Config defaultConfig();`
  - `constexpr uint32_t CFG_DEF_TOUCH_PRESS = 87000, CFG_DEF_TOUCH_RELEASE = 73000;`
  - `constexpr size_t CONFIG_MAX_BYTES = 2048;`
  - `enum ConfigResult { CFG_OK, CFG_PARSE_ERROR, CFG_TOO_LARGE };`
  - `typedef void (*ConfigRejectFn)(const char *key);`
  - `ConfigResult applyConfigJson(Config &c, const char *json, size_t len, ConfigRejectFn reject = nullptr);`

- [ ] **Step 1: Write the failing test**

Create `tests/test_config.cpp`:

```cpp
// Host-side tests for AppConfig.h. Build and run (from the sketch folder):
//   g++ -std=c++17 -I ~/Documents/Arduino/libraries/ArduinoJson/src -I . \
//       tests/test_config.cpp -o <scratch>/test_config && <scratch>/test_config sdcard-example/sonif/config.json
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "AppConfig.h"

static std::vector<std::string> rejected;
static void onReject(const char *key) { rejected.push_back(key); }

static ConfigResult run(Config &c, const std::string &json) {
  rejected.clear();
  return applyConfigJson(c, json.c_str(), json.size(), onReject);
}
static bool near(float a, float b) { return std::fabs(a - b) < 1e-6f; }
static bool rejectedKey(const char *k) {
  for (auto &r : rejected) if (r == k) return true;
  return false;
}
static void expectDefaults(const Config &c) {
  Config d = defaultConfig();
  assert(!strcmp(c.mainFile, d.mainFile) && !strcmp(c.eggFile, d.eggFile));
  assert(c.eggOddsPerSec == d.eggOddsPerSec && near(c.overlayGain, d.overlayGain));
  assert(c.eggResumesAfterPause == d.eggResumesAfterPause);
  assert(near(c.playVolume, d.playVolume) && c.fadeMs == d.fadeMs);
  assert(c.touchPress == d.touchPress && c.touchRelease == d.touchRelease);
  assert(c.ledBrightness == d.ledBrightness && near(c.codecVolume, d.codecVolume));
}

int main(int argc, char **argv) {
  { // defaults are exactly the values currently in the sketch
    Config c = defaultConfig();
    assert(!strcmp(c.mainFile, "/sonif/provasample.mp3"));
    assert(!strcmp(c.eggFile, "/sonif/voice.mp3"));
    assert(c.eggOddsPerSec == 600 && near(c.overlayGain, 1.5f) && !c.eggResumesAfterPause);
    assert(near(c.playVolume, 0.3f) && c.fadeMs == 150);
    assert(c.touchPress == 87000 && c.touchRelease == 73000);
    assert(c.ledBrightness == 60 && near(c.codecVolume, 0.8f));
  }
  { // empty object changes nothing
    Config c = defaultConfig();
    assert(run(c, "{}") == CFG_OK && rejected.empty());
    expectDefaults(c);
  }
  { // full valid file
    Config c = defaultConfig();
    assert(run(c, R"({"mainFile":"/a/b.mp3","eggFile":"/a/c.mp3","eggOddsPerSec":3,
      "overlayGain":2.0,"eggResumesAfterPause":true,"playVolume":0.5,"fadeMs":400,
      "touchPress":90000,"touchRelease":60000,"ledBrightness":20,"codecVolume":1})") == CFG_OK);
    assert(rejected.empty());
    assert(!strcmp(c.mainFile, "/a/b.mp3") && !strcmp(c.eggFile, "/a/c.mp3"));
    assert(c.eggOddsPerSec == 3 && near(c.overlayGain, 2.0f) && c.eggResumesAfterPause);
    assert(near(c.playVolume, 0.5f) && c.fadeMs == 400);
    assert(c.touchPress == 90000 && c.touchRelease == 60000);
    assert(c.ledBrightness == 20 && near(c.codecVolume, 1.0f));
  }
  { // partial file: other keys untouched; unknown keys ignored silently
    Config c = defaultConfig();
    assert(run(c, R"({"eggOddsPerSec":10,"somethingElse":true})") == CFG_OK);
    assert(rejected.empty() && c.eggOddsPerSec == 10 && c.fadeMs == 150);
  }
  { // wrong types: default kept, key reported, other keys still apply
    Config c = defaultConfig();
    assert(run(c, R"({"fadeMs":"fast","overlayGain":"loud","eggResumesAfterPause":1,
      "mainFile":5,"ledBrightness":1.5,"eggOddsPerSec":-4,"codecVolume":0.5})") == CFG_OK);
    assert(rejectedKey("fadeMs") && rejectedKey("overlayGain") && rejectedKey("eggResumesAfterPause"));
    assert(rejectedKey("mainFile") && rejectedKey("ledBrightness") && rejectedKey("eggOddsPerSec"));
    assert(c.fadeMs == 150 && near(c.overlayGain, 1.5f) && !c.eggResumesAfterPause);
    assert(!strcmp(c.mainFile, "/sonif/provasample.mp3") && c.ledBrightness == 60 && c.eggOddsPerSec == 600);
    assert(near(c.codecVolume, 0.5f));
  }
  { // out of range
    Config c = defaultConfig();
    assert(run(c, R"({"playVolume":7,"codecVolume":-0.1,"overlayGain":0,"fadeMs":0,
      "eggOddsPerSec":0,"ledBrightness":256})") == CFG_OK);
    assert(rejectedKey("playVolume") && rejectedKey("codecVolume") && rejectedKey("overlayGain"));
    assert(rejectedKey("fadeMs") && rejectedKey("eggOddsPerSec") && rejectedKey("ledBrightness"));
    expectDefaults(c);
  }
  { // boundaries that are valid
    Config c = defaultConfig();
    assert(run(c, R"({"playVolume":1,"codecVolume":0,"overlayGain":3,"ledBrightness":255,
      "eggOddsPerSec":1,"fadeMs":1})") == CFG_OK);
    assert(rejected.empty() && near(c.playVolume, 1.0f) && near(c.codecVolume, 0.0f));
    assert(near(c.overlayGain, 3.0f) && c.ledBrightness == 255 && c.eggOddsPerSec == 1 && c.fadeMs == 1);
  }
  { // paths: empty and too long are rejected; 95 characters is accepted
    Config c = defaultConfig();
    std::string p95(95, 'x'), p96(96, 'y');
    assert(run(c, "{\"mainFile\":\"\",\"eggFile\":\"" + p96 + "\"}") == CFG_OK);
    assert(rejectedKey("mainFile") && rejectedKey("eggFile"));
    expectDefaults(c);
    assert(run(c, "{\"mainFile\":\"" + p95 + "\"}") == CFG_OK);
    assert(rejected.empty() && std::string(c.mainFile) == p95);
  }
  { // touch pair: inverted values revert BOTH to defaults
    Config c = defaultConfig();
    assert(run(c, R"({"touchPress":50000,"touchRelease":60000})") == CFG_OK);
    assert(c.touchPress == CFG_DEF_TOUCH_PRESS && c.touchRelease == CFG_DEF_TOUCH_RELEASE);
    assert(rejectedKey("touchRelease"));
    // only one of the pair given so that the pair becomes inverted
    Config d = defaultConfig();
    assert(run(d, R"({"touchPress":50000})") == CFG_OK);
    assert(d.touchPress == CFG_DEF_TOUCH_PRESS && d.touchRelease == CFG_DEF_TOUCH_RELEASE);
    // equal values are inverted too
    Config e = defaultConfig();
    assert(run(e, R"({"touchPress":70000,"touchRelease":70000})") == CFG_OK);
    assert(e.touchPress == CFG_DEF_TOUCH_PRESS);
  }
  { // unparseable / wrong shape: defaults, error result, struct untouched
    const char *bad[] = {"", "   ", "{", "{\"fadeMs\":", "not json", "[1,2]", "42", "\"x\"", "null"};
    for (const char *b : bad) {
      Config c = defaultConfig();
      assert(run(c, b) == CFG_PARSE_ERROR);
      expectDefaults(c);
    }
  }
  { // a bad file must not leave a half-applied struct
    Config c = defaultConfig();
    assert(run(c, R"({"fadeMs":999,"eggOddsPerSec":)") == CFG_PARSE_ERROR);
    expectDefaults(c);
  }
  { // oversize
    Config c = defaultConfig();
    std::string big = "{\"fadeMs\":999,\"pad\":\"" + std::string(CONFIG_MAX_BYTES, 'a') + "\"}";
    assert(run(c, big) == CFG_TOO_LARGE);
    expectDefaults(c);
    std::string exact(CONFIG_MAX_BYTES, ' ');
    exact.replace(0, 2, "{}");
    assert(run(c, exact) == CFG_OK);
  }
  { // null reject callback is allowed
    Config c = defaultConfig();
    assert(applyConfigJson(c, "{\"fadeMs\":\"x\"}", 14) == CFG_OK);
  }
  if (argc > 1) { // the sample file shipped in sdcard-example equals the defaults
    std::ifstream f(argv[1]);
    assert(f.good());
    std::stringstream ss;
    ss << f.rdbuf();
    Config c = defaultConfig();
    assert(run(c, ss.str()) == CFG_OK);
    assert(rejected.empty());
    expectDefaults(c);
  }
  printf("all config tests passed\n");
  return 0;
}
```

- [ ] **Step 2: Run the test to verify it fails**

Run (scratch dir from the session, referred to as `$S`):
```bash
g++ -std=c++17 -I ~/Documents/Arduino/libraries/ArduinoJson/src -I . tests/test_config.cpp -o $S/test_config
```
Expected: FAIL to compile with `fatal error: AppConfig.h: No such file or directory`.

- [ ] **Step 3: Write the implementation**

Create `AppConfig.h`:

```cpp
// AppConfig.h
//
// Tunable values read from /sonif/config.json at boot. Kept hardware-free
// (ArduinoJson only) so it can be unit-tested on a computer; see
// tests/test_config.cpp. The sketch owns the Config instance and does the
// SD-card I/O.
#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#include <ArduinoJson.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

constexpr size_t CONFIG_MAX_BYTES = 2048;
constexpr uint32_t CFG_DEF_TOUCH_PRESS = 87000;
constexpr uint32_t CFG_DEF_TOUCH_RELEASE = 73000;

struct Config {
  char mainFile[96];
  char eggFile[96];
  uint32_t eggOddsPerSec;
  float overlayGain;
  bool eggResumesAfterPause;
  float playVolume;
  uint32_t fadeMs;
  uint32_t touchPress;
  uint32_t touchRelease;
  uint8_t ledBrightness;
  float codecVolume;
};

inline Config defaultConfig() {
  Config c;
  strcpy(c.mainFile, "/sonif/provasample.mp3");
  strcpy(c.eggFile, "/sonif/voice.mp3");
  c.eggOddsPerSec = 600;
  c.overlayGain = 1.5f;
  c.eggResumesAfterPause = false;
  c.playVolume = 0.3f;
  c.fadeMs = 150;
  c.touchPress = CFG_DEF_TOUCH_PRESS;
  c.touchRelease = CFG_DEF_TOUCH_RELEASE;
  c.ledBrightness = 60;
  c.codecVolume = 0.8f;
  return c;
}

enum ConfigResult { CFG_OK, CFG_PARSE_ERROR, CFG_TOO_LARGE };

// Called with the key name of every value that was rejected.
typedef void (*ConfigRejectFn)(const char *key);

namespace cfgdetail {

inline bool str(JsonVariantConst v, char *dst, size_t cap) {
  if (!v.is<const char *>()) return false;
  const char *s = v.as<const char *>();
  size_t n = strlen(s);
  if (n == 0 || n >= cap) return false;
  memcpy(dst, s, n + 1);
  return true;
}

inline bool uintIn(JsonVariantConst v, uint32_t lo, uint32_t hi, uint32_t &out) {
  if (!v.is<uint32_t>()) return false;  // false for strings, floats, negatives
  uint32_t x = v.as<uint32_t>();
  if (x < lo || x > hi) return false;
  out = x;
  return true;
}

// lo/hi bounds; loInclusive says whether x == lo is allowed.
inline bool floatIn(JsonVariantConst v, float lo, bool loInclusive, float hi, float &out) {
  if (!v.is<float>()) return false;  // true for ints and floats, false for strings
  float x = v.as<float>();
  if (x > hi || x < lo || (!loInclusive && x == lo)) return false;
  out = x;
  return true;
}

}  // namespace cfgdetail

// Overrides fields of `c` from the JSON text. Only keys that are present,
// of the right type and in range are applied; each rejected key is reported
// through `reject`. On CFG_PARSE_ERROR / CFG_TOO_LARGE `c` is left untouched.
inline ConfigResult applyConfigJson(Config &c, const char *json, size_t len,
                                    ConfigRejectFn reject = nullptr) {
  using namespace cfgdetail;
  if (len > CONFIG_MAX_BYTES) return CFG_TOO_LARGE;

  JsonDocument doc;
  if (deserializeJson(doc, json, len)) return CFG_PARSE_ERROR;
  if (!doc.is<JsonObject>()) return CFG_PARSE_ERROR;

  auto bad = [&](const char *key) { if (reject) reject(key); };
  auto present = [&](const char *key) { return !doc[key].isNull(); };

  if (present("mainFile") && !str(doc["mainFile"], c.mainFile, sizeof(c.mainFile))) bad("mainFile");
  if (present("eggFile") && !str(doc["eggFile"], c.eggFile, sizeof(c.eggFile))) bad("eggFile");
  if (present("eggOddsPerSec") && !uintIn(doc["eggOddsPerSec"], 1, UINT32_MAX, c.eggOddsPerSec)) bad("eggOddsPerSec");
  if (present("overlayGain") && !floatIn(doc["overlayGain"], 0.0f, false, 3.0f, c.overlayGain)) bad("overlayGain");
  if (present("eggResumesAfterPause")) {
    if (doc["eggResumesAfterPause"].is<bool>()) c.eggResumesAfterPause = doc["eggResumesAfterPause"].as<bool>();
    else bad("eggResumesAfterPause");
  }
  if (present("playVolume") && !floatIn(doc["playVolume"], 0.0f, false, 1.0f, c.playVolume)) bad("playVolume");
  if (present("fadeMs") && !uintIn(doc["fadeMs"], 1, UINT32_MAX, c.fadeMs)) bad("fadeMs");
  if (present("touchPress") && !uintIn(doc["touchPress"], 1, UINT32_MAX, c.touchPress)) bad("touchPress");
  if (present("touchRelease") && !uintIn(doc["touchRelease"], 1, UINT32_MAX, c.touchRelease)) bad("touchRelease");
  if (present("ledBrightness")) {
    uint32_t b;
    if (uintIn(doc["ledBrightness"], 0, 255, b)) c.ledBrightness = (uint8_t)b;
    else bad("ledBrightness");
  }
  if (present("codecVolume") && !floatIn(doc["codecVolume"], 0.0f, true, 1.0f, c.codecVolume)) bad("codecVolume");

  // Touch hysteresis needs release < press; otherwise touch would not work.
  if (c.touchRelease >= c.touchPress) {
    c.touchPress = CFG_DEF_TOUCH_PRESS;
    c.touchRelease = CFG_DEF_TOUCH_RELEASE;
    bad("touchRelease");
  }
  return CFG_OK;
}

#endif
```

Note: the parse-error cases leave `c` untouched because nothing is written before parsing succeeds.

- [ ] **Step 4: Run the test to verify it passes**

Run:
```bash
g++ -std=c++17 -I ~/Documents/Arduino/libraries/ArduinoJson/src -I . tests/test_config.cpp -o $S/test_config && $S/test_config sdcard-example/sonif/config.json
```
Expected: prints `all config tests passed`. If an assertion fails, the message names the line; fix `AppConfig.h` (or the test, if the test is wrong), never loosen a range to make a test pass.

- [ ] **Step 5: Commit**

```bash
git add AppConfig.h tests/test_config.cpp sdcard-example README.md docs
git commit -m "feat: AppConfig.h JSON config parsing with host tests, sample config and README"
```

---

### Task 2: Load the config in the sketch

**Files:**
- Modify: `CapacitiveButton.h`, `CapacitiveButton.cpp` (add setter)
- Modify: `testaudio_sp32s3_ai_smart_speaker_play_from_card.ino`

**Interfaces:**
- Consumes: everything produced by Task 1.
- Produces: `Config appCfg`, `void loadConfig()`, `CapacitiveButton::setThresholds(uint32_t press, uint32_t release)`.

- [ ] **Step 1: Add the threshold setter**

In `CapacitiveButton.h`, after the `setEmaShift` line add:
```cpp
  void setThresholds(uint32_t press, uint32_t release) {
    _pressThreshold = press;
    _releaseThreshold = release;
  }
```

- [ ] **Step 2: Include the header and create the global**

In the sketch, after `#include <Adafruit_NeoPixel.h>` add `#include "AppConfig.h"`. After the `enum FadeState { ... };` block (before the mixer section) add:
```cpp
// Tunable values; defaults come from AppConfig.h and may be overridden by
// /sonif/config.json (see loadConfig). Named appCfg because setup() already
// has a local `cfg` for the kit.
Config appCfg = defaultConfig();
```

- [ ] **Step 3: Replace the fixed values with `appCfg` fields**

Make exactly these replacements:
- Delete `const char *loopFile = "/sonif/provasample.mp3";`; every use of `loopFile` (in `setup()` and at the end of `loop()`) becomes `appCfg.mainFile`.
- Delete `const char *EGG_FILE = "/sonif/voice.mp3";`; every `EGG_FILE` (in `checkEggFile`, `startEgg`) becomes `appCfg.eggFile`.
- Delete `const float OVERLAY_GAIN = 1.5f;` and its comment block's `const` line (keep the comment, move it above the `Config` default note in `AppConfig.h` is not required); in `updateEggVolume` use `appCfg.overlayGain`.
- Delete the `#define EGG_RESUMES_AFTER_PAUSE 0` block with its comment. In `loop()` replace
  ```cpp
  #if !EGG_RESUMES_AFTER_PAUSE
    if (eggState == EGG_PLAYING && !touching && !player.isActive())
      abortEgg();
  #endif
  ```
  with
  ```cpp
    if (!appCfg.eggResumesAfterPause && eggState == EGG_PLAYING && !touching && !player.isActive())
      abortEgg();
  ```
- Delete `const float PLAY_VOLUME = 0.3f;` and `const uint32_t FADE_MS = 150;`. In `updateFade` use `appCfg.fadeMs` and `appCfg.playVolume`; in `updateLed` use `appCfg.playVolume`.
- Delete `#define EGG_ODDS_PER_SEC 600 // 600` and its comment; in `rollEgg` use `appCfg.eggOddsPerSec`.
- Delete `#define TOUCH_PRESS_THRESHOLD ...` and `#define TOUCH_RELEASE_THRESHOLD ...` (keep the comment explaining the measured clusters, moved above the `touchBtn` line). Construct with the defaults: `CapacitiveButton touchBtn(TOUCH_PIN, CFG_DEF_TOUCH_PRESS, CFG_DEF_TOUCH_RELEASE);`.

Run `grep -nE "loopFile|EGG_FILE|OVERLAY_GAIN|EGG_RESUMES|PLAY_VOLUME|FADE_MS|EGG_ODDS|TOUCH_PRESS_THRESHOLD|TOUCH_RELEASE_THRESHOLD" *.ino`. Expected: no matches except in comments.

- [ ] **Step 4: Add `loadConfig()` before `setup()`**

```cpp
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
  Serial.printf("[CFG] main=%s egg=%s odds=1/%lu gain=%.2f resume=%d vol=%.2f fade=%lums touch=%lu/%lu led=%u codec=%.2f\n",
                appCfg.mainFile, appCfg.eggFile, (unsigned long)appCfg.eggOddsPerSec, appCfg.overlayGain,
                appCfg.eggResumesAfterPause, appCfg.playVolume, (unsigned long)appCfg.fadeMs,
                (unsigned long)appCfg.touchPress, (unsigned long)appCfg.touchRelease,
                appCfg.ledBrightness, appCfg.codecVolume);
}
```
(`f.read` fills at most `sizeof(buf)` = 2049 bytes, so a 2049th byte reveals an oversize file through `CFG_TOO_LARGE`.)

- [ ] **Step 5: Reorder `setup()` so the config is loaded after the card mounts**

Keep the early calls as they are, using the defaults (so nothing is loud or dark before the card is read): `kit.setVolume(appCfg.codecVolume);` and `ledRing.setBrightness(appCfg.ledBrightness);` replace the literals `0.8` and `60`. Then replace
```cpp
  player.setPath(loopFile);
  // player.setIndex(0); // 2nd file

  checkEggFile();
```
with
```cpp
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
```

- [ ] **Step 6: Verify both compile variants**

Run the compile command twice: as is, and with `CALIBRATE_TOUCH` changed to 1 on a scratch copy of the sketch (copy the folder to the scratch dir, sed the `#define CALIBRATE_TOUCH 0`, compile, delete the copy).
Expected: both end with `Sketch uses ... bytes`, no `error`. Fix any leftover reference found by the compiler.

- [ ] **Step 7: Hardware check (the user runs these; copy `sdcard-example/sonif/config.json` to the card first)**

Open the serial monitor at 115200 and reboot after each card edit.
1. Defaults file: boot log shows `[CFG] /sonif/config.json loaded` and the `main=... led=60 codec=0.80` line; touch, fades, LED and the egg behave exactly as before.
2. Delete `config.json`: `not found, using defaults` once; behaviour unchanged.
3. Change `eggOddsPerSec` to 3, `overlayGain` to 1.0, `ledBrightness` to 20: the log line shows them; the voice appears within seconds, quieter than before; the LED ring is dimmer.
4. Break the JSON (delete a closing brace): `could not parse JSON, using defaults`; boots normally.
5. `"fadeMs": "fast"` and `"playVolume": 7`: two `bad value` lines naming those keys; everything else still applies.
6. `"touchPress": 50000` alone: touch behaves as with defaults.
7. `"mainFile": "/sonif/nope.mp3"`: the same behaviour as a missing main file today (no reboot loop).

- [ ] **Step 8: Commit**

```bash
git add CapacitiveButton.h testaudio_sp32s3_ai_smart_speaker_play_from_card.ino
git commit -m "feat: read tunable values from /sonif/config.json at boot"
```
