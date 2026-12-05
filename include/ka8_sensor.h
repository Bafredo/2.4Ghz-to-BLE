#pragma once

#include <Arduino.h>

/**
 * 2-wire synchronous serial driver for KA8 / PAW3204-compatible optical mouse sensors.
 *
 * Bus stays Hi-Z (INPUT) until begin() or a read/write call is explicitly invoked,
 * preventing bus contention or back-powering when the mouse board is unpowered or
 * still connected to its original controller IC.
 */
class Ka8Sensor {
public:
  struct MotionSample {
    uint8_t status;
    int8_t dx;
    int8_t dy;
    bool moved() const { return (status & 0x80) != 0; }
    bool valid() const { return (status & 0x60) == 0 && status != 0xFF; }
  };

  Ka8Sensor(int sclkPin, int sdioPin, uint16_t halfClockUs = 4)
      : sclkPin_(sclkPin), sdioPin_(sdioPin), halfClockUs_(halfClockUs) {}

  void setPins(int sclkPin, int sdioPin) {
    release();
    sclkPin_ = sclkPin;
    sdioPin_ = sdioPin;
  }

  int sclkPin() const { return sclkPin_; }
  int sdioPin() const { return sdioPin_; }

  /** Put both lines into safe Hi-Z (INPUT) state. */
  void release() {
    if (sclkPin_ >= 0) pinMode(sclkPin_, INPUT);
    if (sdioPin_ >= 0) pinMode(sdioPin_, INPUT);
    active_ = false;
  }

  /** Pulse SCLK LOW (>= tRESYNC) then hold HIGH past tSIWTT to resync serial state machine. */
  void resync(uint32_t idleHighMs = 400) {
    pinMode(sdioPin_, INPUT);
    pinMode(sclkPin_, OUTPUT);
    digitalWrite(sclkPin_, LOW);
    delayMicroseconds(10);
    digitalWrite(sclkPin_, HIGH);
    active_ = true;
    delay(idleHighMs);
  }

  uint8_t readRegister(uint8_t addr) {
    ensureActive();
    portENTER_CRITICAL(&mux_);
    writeByte(addr & 0x7F);
    pinMode(sdioPin_, INPUT);
    delayMicroseconds(4);  // Turnaround before clocking data out
    uint8_t val = readByte();
    portEXIT_CRITICAL(&mux_);
    delayMicroseconds(4);  // > tSRR (250 ns)
    return val;
  }

  void writeRegister(uint8_t addr, uint8_t value) {
    ensureActive();
    portENTER_CRITICAL(&mux_);
    writeByte(addr | 0x80);
    writeByte(value);
    portEXIT_CRITICAL(&mux_);
    delayMicroseconds(120);  // > tSWR (100 us)
  }

  MotionSample readMotion() {
    MotionSample sample{};
    sample.status = readRegister(0x02);
    if (sample.valid() && sample.moved()) {
      sample.dx = static_cast<int8_t>(readRegister(0x03));
      sample.dy = static_cast<int8_t>(readRegister(0x04));
    }
    return sample;
  }

private:
  int sclkPin_;
  int sdioPin_;
  uint16_t halfClockUs_;
  bool active_ = false;
  portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;

  void ensureActive() {
    if (!active_) {
      resync(50);
    }
  }

  void writeByte(uint8_t data) {
    pinMode(sdioPin_, OUTPUT);
    for (int bit = 7; bit >= 0; --bit) {
      digitalWrite(sclkPin_, LOW);
      digitalWrite(sdioPin_, (data >> bit) & 0x01);
      delayMicroseconds(halfClockUs_);
      digitalWrite(sclkPin_, HIGH);
      delayMicroseconds(halfClockUs_);
    }
  }

  uint8_t readByte() {
    uint8_t value = 0;
    pinMode(sdioPin_, INPUT);
    for (int bit = 7; bit >= 0; --bit) {
      digitalWrite(sclkPin_, LOW);
      delayMicroseconds(halfClockUs_);
      digitalWrite(sclkPin_, HIGH);
      if (digitalRead(sdioPin_)) {
        value |= static_cast<uint8_t>(1U << bit);
      }
      delayMicroseconds(halfClockUs_);
    }
    return value;
  }
};
