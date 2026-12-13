#include "qingping_clock_number.h"
#include "esphome/core/log.h"

#include <cmath>

#ifdef USE_ESP32

namespace esphome::qingping_clock {

ESPHOME_LOG_TAG(TAG, "qingping_clock.number");

void QingpingClockNumber::setup() {
  this->parent_->add_on_config_callback([this](const uint8_t *config, size_t len) {
    uint32_t field = 0;
    if (!config_field(config, len, this->index_, this->width_, true, &field))
      return;
    if (this->width_ == 1)
      field = (field & this->mask_) >> this->shift_;
    this->publish_state(static_cast<float>(field * this->multiplier_));
  });
}

void QingpingClockNumber::dump_config() {
  LOG_NUMBER("", "Qingping clock number", this);
  ESP_LOGCONFIG(TAG, "  Settings byte: %u, width: %u, mask: 0x%02X", this->index_, this->width_, this->mask_);
}

void QingpingClockNumber::control(float value) {
  // The state is published once the clock confirmed the change
  const auto field = static_cast<uint32_t>(std::lround(value / this->multiplier_));
  if (this->width_ == 1) {
    this->parent_->set_config_bits(this->index_, this->mask_, static_cast<uint8_t>(field << this->shift_));
    return;
  }
  ConfigPatch patch;
  set_config_field(&patch, this->index_, this->width_, true, field);
  this->parent_->apply_config_patch(patch);
}

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
