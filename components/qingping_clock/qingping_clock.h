#pragma once

#include "esphome/components/ble_client/ble_client.h"
#include "esphome/components/time/real_time_clock.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/core/preferences.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "qingping_protocol.h"

#include <new>
#include <span>

#ifdef USE_ESP32

namespace esphome::qingping_clock {

enum class ClockState : uint8_t {
  IDLE,
  CONNECTING,             // waiting for the BLE client to connect and discover the services
  ENABLING_NOTIFY,        // enabling the notifications of the acknowledgement and settings characteristics
  PAIRING,                // 11 01 <token> sent, repeated until the clock is in pairing mode
  AUTHENTICATING,         // 11 02 <token> sent
  READING_BATTERY,        // battery level (0x2A19) requested
  READING_FIRMWARE,       // 01 0d sent, waiting for the firmware version
  SETTING_TIME,           // 05 09 <timestamp> sent
  READING_CONFIG,         // 01 02 sent, waiting for the settings
  WRITING_CONFIG,         // 13 01 ... sent with the current UTC offset and the requested changes
  VERIFYING_CONFIG,       // 01 02 sent again, the settings must hold the written changes
  READING_ALARMS,         // 01 06 sent, waiting for the packets of all alarm slots
  WRITING_ALARMS,         // 07 05 <slot> <entry> sent for a changed slot
  VERIFYING_ALARMS,       // 01 06 sent again, the alarms must hold the written changes
  TESTING_VOLUME,         // 02 04 <volume> sent, the test tone plays
  PREVIEWING_BRIGHTNESS,  // 02 03 <level> sent, the display brightness is set live
  WAITING_SENSORS,        // waiting for the first live sensor data before disconnecting
};

/// The alarms of a clock (about 400 bytes), in static storage which code generation emits only if an alarm entity
/// is configured
struct AlarmState {
  AlarmTable table{};
  /// Changes requested by the entities, not written yet
  AlarmPatches pending{};
  /// Changes of the running sync, given back to pending if the write fails
  AlarmPatches writing{};
};

/// The steps of a sync after the authentication, in this order. A step not needed is skipped.
enum class SyncStep : uint8_t {
  BATTERY,             // battery level, if the sensor is configured
  FIRMWARE,            // firmware version, once per boot if the text sensor is configured
  TIME,                // time, unless set_time is false
  SETTINGS,            // read the settings, write the changes and the UTC offset, verify
  ALARMS,              // read the alarms, write the changes, verify; if an alarm entity is configured
  PREVIEW_BRIGHTNESS,  // set the display brightness live, if requested
  TEST_VOLUME,         // play the test tone, if requested
  SENSORS,             // wait for the live sensor data, if a sensor is configured and none arrived yet
  DONE,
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
  void set_log_token(bool log_token) { this->log_token_ = log_token; }
  void set_token(const Token &token) {
    this->token_ = token;
    this->token_from_yaml_ = true;
  }
  void set_preference_key(uint32_t key) { this->preference_key_ = key; }
  void set_pairing_timeout(uint32_t timeout) { this->pairing_timeout_ = timeout; }
  /// Whether time and timezone of the clock are set. Without, only the settings are read and written.
  void set_set_time(bool set_time) { this->set_time_ = set_time; }
  /// How often a failed sync is retried, -1: forever
  void set_max_retries(int32_t max_retries) { this->max_retries_ = max_retries; }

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

  /// Plays the test tone of the clock (a short scale, not the ringtone) at the volume of the settings, after the
  /// pending changes were written
  void test_volume();

  /// Sets the display brightness live without changing the stored settings, after the pending changes were written.
  /// The level is the brightness in 10 % steps (0-10). The clock keeps it until it dims by its own schedule.
  void preview_brightness(uint8_t level);

  /// Changes bits of the settings: written with the next sync, which starts right away
  void set_config_bits(size_t index, uint8_t bits, uint8_t value);
  /// Changes several bytes of the settings at once
  void apply_config_patch(const ConfigPatch &patch);
  /// Changes a number field of the settings to value: a bit field of one byte (mask, value = field * multiplier) or
  /// a little endian field of several bytes (width)
  void set_config_number(uint8_t index, uint8_t mask, uint8_t width, uint8_t multiplier, float value);
  /// Changes bits of an alarm entry: written with the next sync, like the settings
  void set_alarm_bits(size_t slot, size_t index, uint8_t bits, uint8_t value);
  /// Reads and writes the alarms with every sync. Code generation passes static storage for one AlarmState if an
  /// alarm entity is configured.
  void set_alarm_storage(std::span<AlarmState> storage) { this->alarms_ = new (storage.data()) AlarmState(); }
#ifdef USE_QINGPING_CLOCK_ALARMS_PUBLISHER
  /// Called with all alarm slots whenever the alarms were read from the clock. Generated from the alarm entities.
  HUB_PUBLISHER(alarms, const AlarmTable &)
#endif

#ifdef USE_QINGPING_CLOCK_CONFIG_PUBLISHER
  /// Called with the settings frame (13 02 ...) whenever the settings were read from the clock. Generated from the
  /// entities of the settings; the frame holds at least CONFIG_MIN_SIZE bytes.
  HUB_PUBLISHER(config, std::span<const uint8_t>)
#endif

 protected:
  struct StoredToken {
    uint8_t token[TOKEN_SIZE];
  } __attribute__((packed));

  void start_(bool pairing);
  /// Starts a sync without resetting the retry counter
  void sync_();
  bool find_handles_(esp_gatt_if_t gattc_if);
  void check_schedule_();
  void on_ready_();
  void on_ack_(uint8_t cmd, uint8_t status);
  void on_config_(const uint8_t *data, uint16_t len);
  void send_auth_(uint8_t cmd);
  /// Starts the next step of the sync which is needed, finishes the sync after the last one
  void next_step_();
  /// Starts a step, false if it is not needed
  bool start_step_(SyncStep step);
  /// Timeout of a step whose failure does not fail the sync
  void arm_optional_step_timeout_(const char *message);
  void request_config_(ClockState next);
  void write_config_(const uint8_t *config, uint16_t len);
  void publish_config_(const uint8_t *config, uint16_t len);
  /// The changes and the UTC offset written by the running sync
  ConfigPatch writing_patch_() const;
  void schedule_changes_();
  bool changes_pending_() const;
  void on_alarms_frame_(const uint8_t *data, uint16_t len);
  void on_alarms_read_();
  void write_next_alarm_(size_t slot);
  void on_alarm_ack_(uint8_t status);
  bool sensors_used_() const { return this->temperature_sensor_ != nullptr || this->humidity_sensor_ != nullptr; }
  void on_sensor_frame_(const uint8_t *data, uint16_t len);
  void write_(uint16_t handle, const uint8_t *data, uint16_t len);
  void arm_step_timeout_(const char *message);
  void finish_();
  /// Aborts the sync or pairing. A failed sync is repeated after a delay if retry is set.
  void fail_(const char *message, bool retry = true);
  void stop_client_();
  void publish_status_(const char *status);
  void log_token_value_();

  time::RealTimeClock *time_{nullptr};
  ESPPreferenceObject pref_;
  uint32_t preference_key_{0};
  uint32_t pairing_timeout_{120000};
  bool set_time_{true};
  int32_t max_retries_{5};
  uint32_t retry_count_{0};

  Token token_{};
  bool token_from_yaml_{false};
  bool token_valid_{false};
  bool log_token_{false};
  bool pairing_{false};
  bool sync_pending_{false};
  bool firmware_version_read_{false};

  ClockState state_{ClockState::IDLE};
  SyncStep step_{SyncStep::DONE};
  uint8_t notifications_pending_{0};
  int32_t synced_offset_minutes_{0};
  bool synced_offset_valid_{false};
  /// Changes requested by the entities, not written yet
  ConfigPatch pending_patch_;
  /// Changes were made within the last CHANGE_DELAY_MS
  bool changes_settling_{false};
  bool test_volume_pending_{false};
  uint8_t volume_{0};
  bool preview_brightness_pending_{false};
  uint8_t preview_brightness_value_{0};
  /// Changes of the running sync: taken from pending_patch_ when the settings were read, given back if the write
  /// fails
  ConfigPatch writing_changes_;
  /// UTC offset written by the running sync
  int32_t writing_offset_{0};

  /// Only set if an alarm entity is configured
  AlarmState *alarms_{nullptr};
  size_t alarm_slot_{0};
  bool alarms_written_{false};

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
