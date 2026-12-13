#pragma once

#include "../qingping_clock.h"
#include "esphome/components/button/button.h"
#include "esphome/core/component.h"

#ifdef USE_ESP32

namespace esphome::qingping_clock {

enum class QingpingClockButtonType : uint8_t {
  SYNC,
  PAIR,
  PREVIEW_RINGTONE,
};

class QingpingClockButton final : public button::Button, public Component {
 public:
  void set_parent(QingpingClock *parent) { this->parent_ = parent; }
  void set_type(QingpingClockButtonType type) { this->type_ = type; }
  void dump_config() override;

 protected:
  void press_action() override;

  QingpingClock *parent_{nullptr};
  QingpingClockButtonType type_{QingpingClockButtonType::SYNC};
};

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
