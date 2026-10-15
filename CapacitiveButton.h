// CapacitiveButton.h
//
// Vendored from https://github.com/johnjphillips/ESP32-Capacitive-Touch-Interface
// (commit as of 2026-09-21) and patched for ESP32-S3 — see CapacitiveButton.cpp
// for why. Kept in the sketch folder rather than as a library so the patch
// travels with this project and isn't silently overwritten by a library update.
#ifndef CAPACITIVE_BUTTON_H
#define CAPACITIVE_BUTTON_H

#include <Arduino.h>

enum ButtonState : uint8_t {
  BUTTON_IDLE = 0,
  BUTTON_PRESSED,
  BUTTON_HELD,
  BUTTON_RELEASED
};

class CapacitiveButton {
public:
  CapacitiveButton(uint8_t touchPin,
                   uint32_t pressThreshold,
                   uint32_t releaseThreshold,
                   unsigned long longPressTime = 1000,
                   unsigned long debounceTime = 50);

  // Updates state machine and returns the current *smoothed* touch value
  uint32_t update();

  bool isShortPressed();
  bool isLongPressed();
  ButtonState getState() const { return _state; }

  // Optional helpers
  uint32_t lastTouchValue() const { return _lastTouchValue; }   // last EMA value
  void setEmaShift(uint8_t shift) { _emaShift = shift; }        // α = 1 / 2^shift
  void setThresholds(uint32_t press, uint32_t release) {
    _pressThreshold = press;
    _releaseThreshold = release;
  }

private:
  // Config
  uint8_t  _touchPin;
  uint32_t _pressThreshold;
  uint32_t _releaseThreshold;
  unsigned long _longPressTime;
  unsigned long _debounceTime;

  // Runtime flags/state
  bool _shortPressDetected;
  bool _longPressDetected;
  unsigned long _lastTouchTime;
  unsigned long _pressStartTime;
  ButtonState _state;

  // EMA smoothing (integer EMA: α = 1 / 2^_emaShift)
  uint32_t _ema = 0;
  bool _emaInit = false;
  uint8_t _emaShift = 2; // default α = 1/8 (tweakable)

  // For external access/telemetry
  uint32_t _lastTouchValue = 0;
};

#endif
