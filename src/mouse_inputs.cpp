#include "mouse_inputs.h"

MouseInputs* MouseInputs::instance_ = nullptr;

static const DRAM_ATTR int8_t kEncoderTransitionTable[16] = {
    0, -1, 1, 0,
    1, 0, 0, -1,
    -1, 0, 0, 1,
    0, 1, -1, 0};

void IRAM_ATTR MouseInputs::onEncoderIsr() {
  if (instance_ == nullptr) return;
  portENTER_CRITICAL_ISR(&instance_->isrMux_);
  uint8_t state = instance_->readEncoderState();
  uint8_t idx = static_cast<uint8_t>((instance_->prevEncState_ << 2) | state);
  instance_->encSteps_ += kEncoderTransitionTable[idx];
  instance_->prevEncState_ = state;
  portEXIT_CRITICAL_ISR(&instance_->isrMux_);
}
