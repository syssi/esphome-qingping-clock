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

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
