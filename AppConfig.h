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
  float duckDb;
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
  c.duckDb = 12.0f;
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
// of the right type and in range are applied (eggOddsPerSec is capped at
// INT32_MAX because the sketch hands it to the signed 32-bit random()); each rejected key is reported
// through `reject`. On CFG_PARSE_ERROR / CFG_TOO_LARGE `c` is left untouched.
inline ConfigResult applyConfigJson(Config &c, const char *json, size_t len,
                                    ConfigRejectFn reject = nullptr) {
  using namespace cfgdetail;
  if (len > CONFIG_MAX_BYTES) return CFG_TOO_LARGE;

  // Some editors (e.g. older Windows Notepad) prepend a UTF-8 byte-order mark,
  // which the JSON parser would reject.
  if (len >= 3 && (uint8_t)json[0] == 0xEF && (uint8_t)json[1] == 0xBB && (uint8_t)json[2] == 0xBF) {
    json += 3;
    len -= 3;
  }

  JsonDocument doc;
  if (deserializeJson(doc, json, len)) return CFG_PARSE_ERROR;
  if (!doc.is<JsonObject>()) return CFG_PARSE_ERROR;

  auto bad = [&](const char *key) { if (reject) reject(key); };
  auto present = [&](const char *key) { return !doc[key].isNull(); };

  if (present("mainFile") && !str(doc["mainFile"], c.mainFile, sizeof(c.mainFile))) bad("mainFile");
  if (present("eggFile") && !str(doc["eggFile"], c.eggFile, sizeof(c.eggFile))) bad("eggFile");
  if (present("eggOddsPerSec") && !uintIn(doc["eggOddsPerSec"], 1, INT32_MAX, c.eggOddsPerSec)) bad("eggOddsPerSec");
  if (present("overlayGain") && !floatIn(doc["overlayGain"], 0.0f, false, 3.0f, c.overlayGain)) bad("overlayGain");
  if (present("duckDb") && !floatIn(doc["duckDb"], 6.0f, true, 40.0f, c.duckDb)) bad("duckDb");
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
    bad("touchPress");
    bad("touchRelease");
  }
  return CFG_OK;
}

#endif
