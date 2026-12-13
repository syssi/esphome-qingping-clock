#include "qingping_clock_switch.h"
#include "esphome/core/log.h"

#ifdef USE_ESP32

namespace esphome::qingping_clock {

ESPHOME_LOG_TAG(TAG, "qingping_clock.switch");

void QingpingClockNightModeSwitch::on_config(std::span<const uint8_t> config) {
  NightWindow window{};
  if (!config_night_window(config.data(), config.size(), &window))
    return;
  const bool enabled = night_window_enabled(window);
  if (enabled)
    this->window_ = window;
  this->publish_state(enabled);
}

void QingpingClockNightModeSwitch::write_state(bool state) {
  // The state is published once the clock confirmed the change
  ConfigPatch patch;
  set_night_window(&patch, state ? this->window_ : NIGHT_MODE_OFF);
  this->parent_->apply_config_patch(patch);
}

void QingpingClockAlarmSwitch::setup() {
  this->parent_->add_on_alarms_callback([this](const AlarmTable &alarms) {
    const auto &entry = alarms[this->slot_];
    this->publish_state(!alarm_empty(entry) && (entry[this->index_] & this->mask_) == this->value_);
  });
}

void QingpingClockAlarmSwitch::dump_config() {
  LOG_SWITCH("", "Qingping clock alarm switch", this);
  ESP_LOGCONFIG(TAG, "  Slot: %u, byte: %u, mask: 0x%02X", this->slot_, this->index_, this->mask_);
}

void QingpingClockAlarmSwitch::write_state(bool state) {
  // The state is published once the clock confirmed the change
  this->parent_->set_alarm_bits(this->slot_, this->index_, this->mask_, state ? this->value_ : 0);
}

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
