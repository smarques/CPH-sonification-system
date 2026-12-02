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
  assert(c.eggOddsPerSec == d.eggOddsPerSec && near(c.overlayGain, d.overlayGain) && near(c.duckDb, d.duckDb));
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
    assert(c.eggOddsPerSec == 600 && near(c.overlayGain, 1.5f) && near(c.duckDb, 12.0f) && !c.eggResumesAfterPause);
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
      "overlayGain":2.0,"duckDb":20,"eggResumesAfterPause":true,"playVolume":0.5,"fadeMs":400,
      "touchPress":90000,"touchRelease":60000,"ledBrightness":20,"codecVolume":1})") == CFG_OK);
    assert(rejected.empty());
    assert(!strcmp(c.mainFile, "/a/b.mp3") && !strcmp(c.eggFile, "/a/c.mp3"));
    assert(c.eggOddsPerSec == 3 && near(c.overlayGain, 2.0f) && near(c.duckDb, 20.0f) && c.eggResumesAfterPause);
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
  { // duckDb: 6..40 inclusive; outside or wrong type is rejected
    Config c = defaultConfig();
    assert(run(c, R"({"duckDb":6})") == CFG_OK && rejected.empty() && near(c.duckDb, 6.0f));
    assert(run(c, R"({"duckDb":40})") == CFG_OK && rejected.empty() && near(c.duckDb, 40.0f));
    c = defaultConfig();
    assert(run(c, R"({"duckDb":5.9})") == CFG_OK && rejectedKey("duckDb") && near(c.duckDb, 12.0f));
    assert(run(c, R"({"duckDb":41})") == CFG_OK && rejectedKey("duckDb") && near(c.duckDb, 12.0f));
    assert(run(c, R"({"duckDb":"deep"})") == CFG_OK && rejectedKey("duckDb") && near(c.duckDb, 12.0f));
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
  { // eggOddsPerSec is passed to a signed 32-bit random(): cap at INT32_MAX
    Config c = defaultConfig();
    assert(run(c, R"({"eggOddsPerSec":2147483647})") == CFG_OK && rejected.empty());
    assert(c.eggOddsPerSec == 2147483647u);
    Config d = defaultConfig();
    assert(run(d, R"({"eggOddsPerSec":2147483648})") == CFG_OK && rejectedKey("eggOddsPerSec"));
    assert(d.eggOddsPerSec == 600);
    Config e = defaultConfig();
    assert(run(e, R"({"eggOddsPerSec":4294967295})") == CFG_OK && rejectedKey("eggOddsPerSec"));
    assert(e.eggOddsPerSec == 600);
  }
  { // UTF-8 byte-order mark (editors on Windows add it) is skipped
    Config c = defaultConfig();
    assert(run(c, "\xEF\xBB\xBF{\"fadeMs\":400}") == CFG_OK && rejected.empty());
    assert(c.fadeMs == 400);
    Config d = defaultConfig();
    assert(run(d, "\xEF\xBB\xBF") == CFG_PARSE_ERROR);  // BOM only
  }
  { // the touch cross rule names both keys
    Config c = defaultConfig();
    assert(run(c, R"({"touchPress":50000})") == CFG_OK);
    assert(rejectedKey("touchPress") && rejectedKey("touchRelease"));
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
