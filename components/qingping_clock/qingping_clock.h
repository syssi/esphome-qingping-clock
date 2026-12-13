#pragma once

#include "esphome/components/ble_client/ble_client.h"
#include "esphome/components/time/real_time_clock.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/core/preferences.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "qingping_protocol.h"

#ifdef USE_ESP32

namespace esphome::qingping_clock {

enum class ClockState : uint8_t {
  IDLE,
  CONNECTING,        // waiting for the BLE client to connect and discover the services
  ENABLING_NOTIFY,   // enabling the notifications of the acknowledgement and settings characteristics
  PAIRING,           // 11 01 <token> sent, repeated until the clock is in pairing mode
  AUTHENTICATING,    // 11 02 <token> sent
  READING_BATTERY,   // battery level (0x2A19) requested
  READING_FIRMWARE,  // 01 0d sent, waiting for the firmware version
  SETTING_TIME,      // 05 09 <timestamp> sent
  READING_CONFIG,    // 01 02 sent, waiting for the settings
  WRITING_CONFIG,    // 13 01 ... sent with the current UTC offset and the requested changes
  VERIFYING_CONFIG,  // 01 02 sent again, the settings must hold the written changes
  READING_ALARMS,    // 01 06 sent, waiting for the packets of all alarm slots
  WRITING_ALARMS,    // 07 05 <slot> <entry> sent for a changed slot
  VERIFYING_ALARMS,  // 01 06 sent again, the alarms must hold the written changes
  PREVIEWING,        // 02 04 <volume> sent, the ringtone plays
  WAITING_SENSORS,   // waiting for the first live sensor data before disconnecting
};

/// Sets the time and the timezone of a Qingping CGD1 Bluetooth alarm clock.
///
/// The clock receives the time in UTC and adds the UTC offset of its settings, so the offset is written whenever
/// it differs from the one of the time source (daylight saving time). The clock accepts commands only after the
/// connection was authenticated with a token, which the clock stores once in pairing mode.
class QingpingClock : public PollingComponent, public ble_client::BLEClientNode {
 public:
  void setup() override;
  void update() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t gattc_if,
                           esp_ble_gattc_cb_param_t *param) override;

  void set_time(time::RealTimeClock *time) { this->time_ = time; }
  void set_token(const Token &token) {
    this->token_ = token;
    this->token_from_yaml_ = true;
  }
  void set_preference_key(uint32_t key) { this->preference_key_ = key; }
  void set_pairing_timeout(uint32_t timeout) { this->pairing_timeout_ = timeout; }
  /// Whether time and timezone of the clock are set. Without, only the settings are read and written.
  void set_set_time(bool set_time) { this->set_time_ = set_time; }
  /// The BLE client is configured with auto_connect: the connection is kept open
  void set_keep_connected(bool keep_connected) { this->keep_connected_ = keep_connected; }

  SUB_SENSOR(temperature)
  SUB_SENSOR(humidity)
  SUB_SENSOR(battery_level)
  SUB_TEXT_SENSOR(status)
  SUB_TEXT_SENSOR(firmware_version)
  SUB_TEXT_SENSOR(ringtone)

  /// Connects to the clock and sets time and timezone
  void sync();
  /// Stores the token in the clock (the clock must be put into pairing mode), then sets time and timezone
  void pair();
  bool is_busy() const { return this->state_ != ClockState::IDLE; }

  /// Plays the ringtone of the settings at their volume, after the pending changes were written
  void preview_ringtone();

  /// Changes bits of the settings: written with the next sync, which starts right away
  void set_config_bits(size_t index, uint8_t bits, uint8_t value);
  /// Changes several bytes of the settings at once
  void apply_config_patch(const ConfigPatch &patch);
  /// Changes bits of an alarm entry: written with the next sync, like the settings
  void set_alarm_bits(size_t slot, size_t index, uint8_t bits, uint8_t value);
  /// Called with all alarm slots whenever the alarms were read from the clock. The alarms are read only if a
  /// callback is registered.
  template<typename F> void add_on_alarms_callback(F &&callback) {
    this->alarms_used_ = true;
    this->alarms_callback_.add(std::forward<F>(callback));
  }

  /// Called with the settings frame (13 02 ...) whenever the settings were read from the clock
  template<typename F> void add_on_config_callback(F &&callback) {
    this->config_callback_.add(std::forward<F>(callback));
  }

 protected:
  struct StoredToken {
    uint8_t token[TOKEN_SIZE];
  } __attribute__((packed));

  void start_(bool pairing);
  bool find_handles_(esp_gatt_if_t gattc_if);
  void check_schedule_();
  void on_ready_();
  void on_ack_(uint8_t cmd, uint8_t status);
  void on_config_(const uint8_t *data, uint16_t len);
  void send_auth_(uint8_t cmd);
  void on_authenticated_();
  void read_firmware_();
  void send_time_();
  void request_config_(ClockState next);
  void write_config_(const uint8_t *config, uint16_t len);
  void on_config_done_();
  void schedule_changes_();
  bool changes_pending_() const;
  void on_alarms_frame_(const uint8_t *data, uint16_t len);
  void on_alarms_read_();
  void write_next_alarm_(size_t slot);
  void on_alarm_ack_(uint8_t status);
  void on_alarms_done_();
  bool sensors_used_() const { return this->temperature_sensor_ != nullptr || this->humidity_sensor_ != nullptr; }
  void on_sensor_frame_(const uint8_t *data, uint16_t len);
  /// Waits for the live sensor data if none was received yet, then finishes
  void complete_();
  void write_(uint16_t handle, const uint8_t *data, uint16_t len);
  void arm_step_timeout_(const char *message);
  void finish_();
  /// Aborts the sync or pairing. A failed sync is repeated after a delay if retry is set.
  void fail_(const char *message, bool retry = true);
  void stop_client_();
  void publish_status_(const char *status);

  time::RealTimeClock *time_{nullptr};
  ESPPreferenceObject pref_;
  uint32_t preference_key_{0};
  uint32_t pairing_timeout_{120000};
  bool set_time_{true};
  bool keep_connected_{false};
  /// Time and timezone are set by the running sync
  bool setting_time_{false};
  /// The notifications of the current connection are enabled
  bool connection_ready_{false};
  /// The current connection was made for a sync and is closed afterwards
  bool own_connection_{false};
  /// A connection not requested by a sync is being set up
  bool adopting_{false};

  Token token_{};
  bool token_from_yaml_{false};
  bool token_valid_{false};
  bool pairing_{false};
  bool sync_pending_{false};
  bool firmware_version_read_{false};

  ClockState state_{ClockState::IDLE};
  uint8_t notifications_pending_{0};
  int32_t synced_offset_minutes_{0};
  bool synced_offset_valid_{false};
  /// Changes requested by the entities, not written yet
  ConfigPatch pending_patch_;
  /// Changes were made within the last CHANGE_DELAY_MS
  bool changes_settling_{false};
  bool preview_pending_{false};
  uint8_t volume_{0};
  /// Changes of the running sync: the UTC offset and the pending changes at the time the settings were read
  ConfigPatch writing_patch_;
  /// User changes of writing_patch_, given back to pending_patch_ if the write fails
  ConfigPatch writing_changes_;
  CallbackManager<void(const uint8_t *, size_t)> config_callback_;

  bool alarms_used_{false};
  AlarmTable alarms_{};
  size_t alarm_slot_{0};
  bool alarms_written_{false};
  AlarmPatches pending_alarms_{};
  AlarmPatches writing_alarms_{};
  CallbackManager<void(const AlarmTable &)> alarms_callback_;

  uint16_t handle_command_{0};
  uint16_t handle_ack_{0};
  uint16_t handle_config_write_{0};
  uint16_t handle_config_read_{0};
  uint16_t handle_sensor_{0};
  uint16_t handle_battery_{0};
  bool sensor_received_{false};
};

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
