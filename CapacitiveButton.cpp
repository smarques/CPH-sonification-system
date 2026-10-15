// CapacitiveButton.cpp
//
// Vendored from https://github.com/johnjphillips/ESP32-Capacitive-Touch-Interface
// (commit as of 2026-09-21), with one change: the press/release comparisons
// in update() are flipped for this chip.
//
// The upstream state machine assumes touching a pad LOWERS touchRead(), which
// is true on the original ESP32 (SOC_TOUCH_SENSOR_VERSION == 1). This board
// is an ESP32-S3 (SOC_TOUCH_SENSOR_VERSION == 2), where touching a pad RAISES
// the reading instead -- confirmed from the installed Arduino core
// (esp32-hal-touch.c): touchInterruptSetThresholdDirection(), which lets you
// pick the trigger direction, exists only in the VERSION==1 code path. On S3
// the direction is fixed by hardware, and it's the opposite of classic ESP32.
// Because the comparison direction was hardcoded rather than configurable,
// no choice of threshold values could fix this upstream -- the state machine
// had to be edited.
#include "CapacitiveButton.h"

CapacitiveButton::CapacitiveButton(uint8_t touchPin, uint32_t pressThreshold, uint32_t releaseThreshold, unsigned long longPressTime, unsigned long debounceTime)
  : _touchPin(touchPin),
    _pressThreshold(pressThreshold),
    _releaseThreshold(releaseThreshold),
    _longPressTime(longPressTime),
    _debounceTime(debounceTime),
    _shortPressDetected(false),
    _longPressDetected(false),
    _lastTouchTime(0),
    _pressStartTime(0),
    _state(BUTTON_IDLE) {
  touchAttachInterrupt(_touchPin, NULL, 0); // Disable interrupt, use polling
}

uint32_t CapacitiveButton::update() {
  // --- Read & smooth ---
  uint32_t raw = touchRead(_touchPin);  // touch_value_t is uint32_t on this chip
  if (!_emaInit) { _ema = raw; _emaInit = true; }
  _ema = _ema - (_ema >> _emaShift) + (raw >> _emaShift); // integer EMA
  uint32_t touchValue = _ema;
  _lastTouchValue = touchValue;

  unsigned long now = millis();

  // --- State machine ---
  // NOTE: comparisons flipped vs. upstream -- see file header. On this chip,
  // a touch RAISES the reading, so "pressed" is now ">" pressThreshold and
  // "released" is "<" releaseThreshold. Calibrate accordingly: pressThreshold
  // should be ABOVE releaseThreshold here (opposite of the upstream README).
  switch (_state) {
    case BUTTON_IDLE:
      if (touchValue > _pressThreshold && (now - _lastTouchTime) > _debounceTime) {
        _state = BUTTON_PRESSED;
        _pressStartTime = now;
        _lastTouchTime = now;
      }
      break;

    case BUTTON_PRESSED:
      if (touchValue > _pressThreshold) {
        if ((now - _pressStartTime) > _longPressTime) {
          _longPressDetected = true;
          _state = BUTTON_HELD;
        }
      } else if (touchValue < _releaseThreshold && (now - _lastTouchTime) > _debounceTime) {
        _shortPressDetected = true;
        _state = BUTTON_RELEASED;
        _lastTouchTime = now;
      }
      break;

    case BUTTON_HELD:
      if (touchValue < _releaseThreshold && (now - _lastTouchTime) > _debounceTime) {
        _state = BUTTON_RELEASED;
        _lastTouchTime = now;
      }
      break;

    case BUTTON_RELEASED:
      _state = BUTTON_IDLE;
      break;
  }

  return touchValue;
}


bool CapacitiveButton::isShortPressed() {
  if (_shortPressDetected) {
    _shortPressDetected = false;
    return true;
  }
  return false;
}

bool CapacitiveButton::isLongPressed() {
  if (_longPressDetected) {
    _longPressDetected = false;
    return true;
  }
  return false;
}
