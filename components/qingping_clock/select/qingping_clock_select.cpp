#include "qingping_clock_select.h"
#include "esphome/core/log.h"

#ifdef USE_ESP32

namespace esphome::qingping_clock {

ESPHOME_LOG_TAG(TAG, "qingping_clock.select");

void QingpingClockFlagSelect::setup() {
  this->parent_->add_on_config_callback([this](const uint8_t *config, size_t len) {
    if (len > CONFIG_FLAGS)
      this->publish_state((config[CONFIG_FLAGS] & this->flag_) != 0 ? 1 : 0);
  });
}

void QingpingClockFlagSelect::dump_config() { LOG_SELECT("", "Qingping clock select", this); }

void QingpingClockFlagSelect::control(size_t index) {
  // The state is published once the clock confirmed the change
  this->parent_->set_config_bits(CONFIG_FLAGS, this->flag_, index != 0 ? this->flag_ : 0);
}

void QingpingClockByteSelect::setup() {
  this->parent_->add_on_config_callback([this](const uint8_t *config, size_t len) {
    if (len <= this->index_)
      return;
    const size_t index = static_cast<uint8_t>(config[this->index_] - this->first_value_);
    if (index < this->size()) {
      this->publish_state(index);
    } else {
      ESP_LOGD(TAG, "'%s': unknown value %u", LOG_STR_ARG(this->get_log_name()), config[this->index_]);
    }
  });
}

void QingpingClockByteSelect::dump_config() {
  LOG_SELECT("", "Qingping clock select", this);
  ESP_LOGCONFIG(TAG, "  Settings byte: %u, first value: %u", this->index_, this->first_value_);
}

void QingpingClockByteSelect::control(size_t index) {
  // The state is published once the clock confirmed the change
  this->parent_->set_config_bits(this->index_, 0xFF, static_cast<uint8_t>(this->first_value_ + index));
}

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
