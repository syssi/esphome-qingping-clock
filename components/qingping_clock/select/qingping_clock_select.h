#pragma once

#include "../qingping_clock.h"
#include "esphome/components/select/select.h"
#include "esphome/core/component.h"

#include <initializer_list>
#include <vector>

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

/// A setting stored in a field of 1 to 4 bytes of the settings (frame order), one value per option
class QingpingClockValueSelect final : public select::Select, public Component {
 public:
  void set_parent(QingpingClock *parent) { this->parent_ = parent; }
  void set_field(uint8_t index, uint8_t width) {
    this->index_ = index;
    this->width_ = width;
  }
  void set_values(std::initializer_list<uint32_t> values) { this->values_ = values; }
  void setup() override;
  void dump_config() override;

 protected:
  void control(size_t index) override;

  QingpingClock *parent_{nullptr};
  uint8_t index_{0};
  uint8_t width_{1};
  std::vector<uint32_t> values_;
};

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
