#include "qingping_clock_button.h"
#include "esphome/core/log.h"

#ifdef USE_ESP32

namespace esphome::qingping_clock {

ESPHOME_LOG_TAG(TAG, "qingping_clock.button");

void QingpingClockButton::dump_config() { LOG_BUTTON("", "Qingping clock button", this); }

void QingpingClockButton::press_action() {
  switch (this->type_) {
    case QingpingClockButtonType::SYNC:
      this->parent_->sync();
      break;
    case QingpingClockButtonType::PAIR:
      this->parent_->pair();
      break;
    case QingpingClockButtonType::PREVIEW_RINGTONE:
      this->parent_->preview_ringtone();
      break;
  }
}

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
