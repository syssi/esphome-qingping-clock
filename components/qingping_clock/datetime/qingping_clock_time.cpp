#include "qingping_clock_time.h"
#include "esphome/core/log.h"

#ifdef USE_ESP32

namespace esphome::qingping_clock {

ESPHOME_LOG_TAG(TAG, "qingping_clock.datetime");

void QingpingClockTime::setup() {
  this->parent_->add_on_config_callback([this](const uint8_t *config, size_t len) {
    if (len <= this->index_ + 1u)
      return;
    this->hour_ = config[this->index_];
    this->minute_ = config[this->index_ + 1];
    this->second_ = 0;
    this->publish_state();
  });
}

void QingpingClockTime::dump_config() {
  LOG_DATETIME_TIME("", "Qingping clock time", this);
  ESP_LOGCONFIG(TAG, "  Settings byte: %u", this->index_);
}

void QingpingClockTime::control(const datetime::TimeCall &call) {
  // The state is published once the clock confirmed the change
  ConfigPatch patch;
  patch.set(this->index_, 0xFF, call.get_hour().value_or(this->hour_));
  patch.set(this->index_ + 1, 0xFF, call.get_minute().value_or(this->minute_));
  this->parent_->apply_config_patch(patch);
}

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
