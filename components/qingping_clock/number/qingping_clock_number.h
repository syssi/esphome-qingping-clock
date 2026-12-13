#pragma once

#include "../qingping_clock.h"
#include "esphome/components/number/number.h"
#include "esphome/core/component.h"

#ifdef USE_ESP32

namespace esphome::qingping_clock {

/// A setting stored in a bit field of the settings: value = field * multiplier
class QingpingClockNumber final : public number::Number, public Component {
 public:
  void set_parent(QingpingClock *parent) { this->parent_ = parent; }
  void set_field(uint8_t index, uint8_t mask, uint8_t shift, uint8_t multiplier) {
    this->index_ = index;
    this->mask_ = mask;
    this->shift_ = shift;
    this->multiplier_ = multiplier;
  }
  void setup() override;
  void dump_config() override;

 protected:
  void control(float value) override;

  QingpingClock *parent_{nullptr};
  uint8_t index_{0};
  uint8_t mask_{0xFF};
  uint8_t shift_{0};
  uint8_t multiplier_{1};
};

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
