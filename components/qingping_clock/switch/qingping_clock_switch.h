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

/// A setting stored in bits of one byte of the settings, e.g. the alarms off flag (inverted)
class QingpingClockFlagSwitch final : public switch_::Switch, public Component {
 public:
  void set_parent(QingpingClock *parent) { this->parent_ = parent; }
  void set_flag(uint8_t index, uint8_t bits, bool inverted) {
    this->index_ = index;
    this->bits_ = bits;
    this->inverted_flag_ = inverted;
  }
  void setup() override;
  void dump_config() override;

 protected:
  void write_state(bool state) override;

  QingpingClock *parent_{nullptr};
  uint8_t index_{CONFIG_FLAGS};
  uint8_t bits_{0};
  bool inverted_flag_{false};
};

/// A part of an alarm: on if the byte of the entry holds value within mask. Off for an empty slot.
class QingpingClockAlarmSwitch final : public switch_::Switch, public Component {
 public:
  void set_parent(QingpingClock *parent) { this->parent_ = parent; }
  void set_field(uint8_t slot, uint8_t index, uint8_t mask, uint8_t value) {
    this->slot_ = slot;
    this->index_ = index;
    this->mask_ = mask;
    this->value_ = value;
  }
  void setup() override;
  void dump_config() override;

 protected:
  void write_state(bool state) override;

  QingpingClock *parent_{nullptr};
  uint8_t slot_{0};
  uint8_t index_{ALARM_ENABLED};
  uint8_t mask_{0xFF};
  uint8_t value_{1};
};

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
