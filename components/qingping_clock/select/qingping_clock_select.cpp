#include "qingping_clock_select.h"
#include "esphome/core/log.h"

#include <cinttypes>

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

void QingpingClockValueSelect::setup() {
  this->parent_->add_on_config_callback([this](const uint8_t *config, size_t len) {
    uint32_t value = 0;
    if (!config_field(config, len, this->index_, this->width_, false, &value))
      return;
    for (size_t i = 0; i < this->values_.size(); i++) {
      if (this->values_[i] == value) {
        this->publish_state(i);
        return;
      }
    }
    // E.g. a ringtone uploaded with the app
    ESP_LOGD(TAG, "'%s': unknown value 0x%0*" PRIX32, LOG_STR_ARG(this->get_log_name()), this->width_ * 2, value);
  });
}

void QingpingClockValueSelect::dump_config() {
  LOG_SELECT("", "Qingping clock select", this);
  ESP_LOGCONFIG(TAG, "  Settings byte: %u, width: %u", this->index_, this->width_);
}

void QingpingClockValueSelect::control(size_t index) {
  if (index >= this->values_.size())
    return;
  // The state is published once the clock confirmed the change
  ConfigPatch patch;
  set_config_field(&patch, this->index_, this->width_, false, this->values_[index]);
  this->parent_->apply_config_patch(patch);
}

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
