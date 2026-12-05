#pragma once

#include <Arduino.h>

/**
 * Debounced mouse button + interrupt-driven quadrature scroll wheel handler.
 *
 * All switches and the scroll encoder common pin are wired to GND (active-low
 * using ESP32 internal pull-ups). Avoid GPIO 34..39 because they lack internal
 * pull-ups.
 */
class MouseInputs {
public:
  MouseInputs(int leftPin, int rightPin, int middlePin, int wheelAPin, int wheelBPin,
              uint16_t debounceMs = 15, int8_t stepsPerDetent = 2)
      : leftPin_(leftPin),
        rightPin_(rightPin),
        middlePin_(middlePin),
        wheelAPin_(wheelAPin),
        wheelBPin_(wheelBPin),
        debounceMs_(debounceMs),
        stepsPerDetent_(stepsPerDetent) {}

  void begin() {
    instance_ = this;
    buttons_[0] = {leftPin_, 0x01, false, false, 0};
    buttons_[1] = {rightPin_, 0x02, false, false, 0};
    buttons_[2] = {middlePin_, 0x04, false, false, 0};

    for (auto& btn : buttons_) {
      pinMode(btn.pin, INPUT_PULLUP);
      bool pressed = (digitalRead(btn.pin) == LOW);
      btn.stablePressed = pressed;
      btn.lastReading = pressed;
      btn.lastChangeMs = millis();
    }

    pinMode(wheelAPin_, INPUT_PULLUP);
    pinMode(wheelBPin_, INPUT_PULLUP);
    prevEncState_ = readEncoderState();
    encSteps_ = 0;

    attachInterrupt(digitalPinToInterrupt(wheelAPin_), onEncoderIsr, CHANGE);
    attachInterrupt(digitalPinToInterrupt(wheelBPin_), onEncoderIsr, CHANGE);
  }

  /** Poll and debounce buttons; returns current 3-bit HID button mask. */
  uint8_t updateButtons() {
    uint32_t now = millis();
    uint8_t mask = 0;
    for (auto& btn : buttons_) {
      bool reading = (digitalRead(btn.pin) == LOW);
      if (reading != btn.lastReading) {
        btn.lastReading = reading;
        btn.lastChangeMs = now;
      }
      if ((now - btn.lastChangeMs) >= debounceMs_) {
        btn.stablePressed = reading;
      }
      if (btn.stablePressed) {
        mask |= btn.bitMask;
      }
    }
    return mask;
  }

  /** Consume accumulated encoder steps and return whole scroll wheel detents. */
  int8_t takeWheelDetents() {
    portENTER_CRITICAL(&isrMux_);
    int32_t steps = encSteps_;
    int32_t detents = steps / stepsPerDetent_;
    encSteps_ = steps - (detents * stepsPerDetent_);
    portEXIT_CRITICAL(&isrMux_);

    if (detents > 127) detents = 127;
    if (detents < -127) detents = -127;
    return static_cast<int8_t>(detents);
  }

  void setStepsPerDetent(int8_t steps) {
    if (steps >= 1 && steps <= 4) {
      stepsPerDetent_ = steps;
    }
  }

  int8_t stepsPerDetent() const { return stepsPerDetent_; }

  void printRawState() const {
    Serial.printf("Raw pins (0=LOW/pressed,1=HIGH): L(GPIO%d)=%d R(GPIO%d)=%d M(GPIO%d)=%d | Wheel A(GPIO%d)=%d B(GPIO%d)=%d\n",
                  leftPin_, digitalRead(leftPin_),
                  rightPin_, digitalRead(rightPin_),
                  middlePin_, digitalRead(middlePin_),
                  wheelAPin_, digitalRead(wheelAPin_),
                  wheelBPin_, digitalRead(wheelBPin_));
  }

private:
  struct ButtonState {
    int pin;
    uint8_t bitMask;
    bool stablePressed;
    bool lastReading;
    uint32_t lastChangeMs;
  };

  int leftPin_;
  int rightPin_;
  int middlePin_;
  int wheelAPin_;
  int wheelBPin_;
  uint16_t debounceMs_;
  int8_t stepsPerDetent_;
  ButtonState buttons_[3]{};

  volatile uint8_t prevEncState_ = 0;
  volatile int32_t encSteps_ = 0;
  volatile int64_t lastEdgeUs_ = 0;
  portMUX_TYPE isrMux_ = portMUX_INITIALIZER_UNLOCKED;

  static MouseInputs* instance_;

  uint8_t readEncoderState() const {
    return static_cast<uint8_t>((digitalRead(wheelAPin_) << 1) | digitalRead(wheelBPin_));
  }

  static void IRAM_ATTR onEncoderIsr();
};
