#pragma once

#include "../qingping_clock.h"
#include "esphome/components/switch/switch.h"
#include "esphome/core/component.h"

#ifdef USE_ESP32

namespace esphome::qingping_clock {

/// Night mode: the clock has no switch of its own, the night brightness applies within the night window. Turning
/// the night mode off writes a window of one minute (like the apps do), turning it on the last window in use.
class QingpingClockNightModeSwitch final : public switch_::Switch, public Component {
 public:
  void set_parent(QingpingClock *parent) { this->parent_ = parent; }
  void set_default_window(uint8_t start_hour, uint8_t start_minute, uint8_t end_hour, uint8_t end_minute) {
    this->window_ = {start_hour, start_minute, end_hour, end_minute};
  }
  void setup() override;
  void dump_config() override;

 protected:
  void write_state(bool state) override;

  QingpingClock *parent_{nullptr};
  /// The window written when the night mode is turned on
  NightWindow window_{22, 0, 7, 0};
};

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
