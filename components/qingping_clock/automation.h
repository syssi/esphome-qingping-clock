#pragma once

#include "esphome/core/automation.h"
#include "esphome/core/helpers.h"
#include "qingping_clock.h"

#ifdef USE_ESP32

namespace esphome::qingping_clock {

template<typename... Ts> class SyncAction final : public Action<Ts...>, public Parented<QingpingClock> {
 public:
  explicit SyncAction(QingpingClock *parent) : Parented<QingpingClock>(parent) {}
  void play(const Ts &...x) override { this->parent_->sync(); }
};

template<typename... Ts> class PairAction final : public Action<Ts...>, public Parented<QingpingClock> {
 public:
  explicit PairAction(QingpingClock *parent) : Parented<QingpingClock>(parent) {}
  void play(const Ts &...x) override { this->parent_->pair(); }
};

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
