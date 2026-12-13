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

void QingpingClockAlarmTime::setup() {
  this->parent_->add_on_alarms_callback([this](const AlarmTable &alarms) {
    const auto &entry = alarms[this->slot_];
    if (alarm_empty(entry))
      return;
    this->hour_ = entry[ALARM_HOUR];
    this->minute_ = entry[ALARM_MINUTE];
    this->second_ = 0;
    this->publish_state();
  });
}

void QingpingClockAlarmTime::dump_config() {
  LOG_DATETIME_TIME("", "Qingping clock alarm time", this);
  ESP_LOGCONFIG(TAG, "  Slot: %u", this->slot_);
}

void QingpingClockAlarmTime::control(const datetime::TimeCall &call) {
  // The state is published once the clock confirmed the change
  this->parent_->set_alarm_bits(this->slot_, ALARM_HOUR, 0xFF, call.get_hour().value_or(this->hour_));
  this->parent_->set_alarm_bits(this->slot_, ALARM_MINUTE, 0xFF, call.get_minute().value_or(this->minute_));
}

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
