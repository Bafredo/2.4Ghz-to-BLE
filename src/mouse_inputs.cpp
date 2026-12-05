#include "mouse_inputs.h"
#include <esp_timer.h>

MouseInputs* MouseInputs::instance_ = nullptr;

static const DRAM_ATTR int8_t kEncoderTransitionTable[16] = {
    0, -1, 1, 0,
    1, 0, 0, -1,
    -1, 0, 0, 1,
    0, 1, -1, 0};

void IRAM_ATTR MouseInputs::onEncoderIsr() {
  if (instance_ == nullptr) return;
  portENTER_CRITICAL_ISR(&instance_->isrMux_);
  int64_t nowUs = esp_timer_get_time();
  uint8_t state = instance_->readEncoderState();
  if (state != instance_->prevEncState_ && (nowUs - instance_->lastEdgeUs_) >= 600) {
    uint8_t idx = static_cast<uint8_t>((instance_->prevEncState_ << 2) | state);
    int8_t step = kEncoderTransitionTable[idx];
    if (step != 0) {
      instance_->encSteps_ += step;
      instance_->prevEncState_ = state;
      instance_->lastEdgeUs_ = nowUs;
    }
  }
  portEXIT_CRITICAL_ISR(&instance_->isrMux_);
}
