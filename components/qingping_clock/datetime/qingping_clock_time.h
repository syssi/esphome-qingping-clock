#pragma once

#include "../qingping_clock.h"
#include "esphome/components/datetime/time_entity.h"
#include "esphome/core/component.h"

#ifdef USE_ESP32

namespace esphome::qingping_clock {

/// Start or end of the night window: hour and minute in two bytes of the settings
class QingpingClockTime final : public datetime::TimeEntity {
 public:
  void set_parent(QingpingClock *parent) { this->parent_ = parent; }
  void set_index(uint8_t index) { this->index_ = index; }
  /// Publishes the time of the settings frame (13 02 ...) read from the clock
  void on_config(std::span<const uint8_t> config);

 protected:
  void control(const datetime::TimeCall &call) override;

  QingpingClock *parent_{nullptr};
  uint8_t index_{CONFIG_NIGHT_START};
};

/// The time of an alarm slot. No state for an empty slot.
class QingpingClockAlarmTime final : public datetime::TimeEntity {
 public:
  void set_parent(QingpingClock *parent) { this->parent_ = parent; }
  void set_slot(uint8_t slot) { this->slot_ = slot; }
  /// Publishes the time of the slot; an empty slot has no time
  void on_alarms(const AlarmTable &alarms);

 protected:
  void control(const datetime::TimeCall &call) override;

  QingpingClock *parent_{nullptr};
  uint8_t slot_{0};
};

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
