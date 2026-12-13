#pragma once

#include "../qingping_clock.h"
#include "esphome/components/select/select.h"
#include "esphome/core/component.h"

#ifdef USE_ESP32

namespace esphome::qingping_clock {

/// A setting stored in one bit of the settings: the first option when the bit is clear, the second when it is set
class QingpingClockFlagSelect final : public select::Select, public Component {
 public:
  void set_parent(QingpingClock *parent) { this->parent_ = parent; }
  void set_flag(uint8_t flag) { this->flag_ = flag; }
  void setup() override;
  void dump_config() override;

 protected:
  void control(size_t index) override;

  QingpingClock *parent_{nullptr};
  uint8_t flag_{0};
};

/// A setting stored in one byte of the settings: option i stands for the value first_value + i (volume 1-5)
class QingpingClockByteSelect final : public select::Select, public Component {
 public:
  void set_parent(QingpingClock *parent) { this->parent_ = parent; }
  void set_byte(uint8_t index, uint8_t first_value) {
    this->index_ = index;
    this->first_value_ = first_value;
  }
  void setup() override;
  void dump_config() override;

 protected:
  void control(size_t index) override;

  QingpingClock *parent_{nullptr};
  uint8_t index_{0};
  uint8_t first_value_{0};
};

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
