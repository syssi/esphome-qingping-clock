#include "qingping_clock_switch.h"

#ifdef USE_ESP32

namespace esphome::qingping_clock {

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

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
