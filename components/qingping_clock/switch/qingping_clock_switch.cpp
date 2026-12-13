#include "qingping_clock_switch.h"
#include "esphome/core/log.h"

#ifdef USE_ESP32

namespace esphome::qingping_clock {

ESPHOME_LOG_TAG(TAG, "qingping_clock.switch");

void QingpingClockNightModeSwitch::setup() {
  this->parent_->add_on_config_callback([this](const uint8_t *config, size_t len) {
    NightWindow window{};
    if (!config_night_window(config, len, &window))
      return;
    const bool enabled = night_window_enabled(window);
    if (enabled)
      this->window_ = window;
    this->publish_state(enabled);
  });
}

void QingpingClockNightModeSwitch::dump_config() {
  LOG_SWITCH("", "Qingping clock night mode", this);
  ESP_LOGCONFIG(TAG, "  Window: %02u:%02u-%02u:%02u", this->window_.start_hour, this->window_.start_minute,
                this->window_.end_hour, this->window_.end_minute);
}

void QingpingClockNightModeSwitch::write_state(bool state) {
  // The state is published once the clock confirmed the change
  ConfigPatch patch;
  set_night_window(&patch, state ? this->window_ : NIGHT_MODE_OFF);
  this->parent_->apply_config_patch(patch);
}

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
