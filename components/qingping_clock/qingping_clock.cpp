#include "qingping_clock.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#include "esphome/core/time.h"

#ifdef USE_ESP32

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace esphome::qingping_clock {

ESPHOME_LOG_TAG(TAG, "qingping_clock");

namespace espbt = esphome::esp32_ble_tracker;

static const char *const SERVICE_UUID = "22210000-554a-4546-5542-46534450464d";
static constexpr uint16_t CHAR_COMMAND = 0x0001;
static constexpr uint16_t CHAR_ACK = 0x0002;
static constexpr uint16_t CHAR_CONFIG_WRITE = 0x000B;
static constexpr uint16_t CHAR_CONFIG_READ = 0x000C;
static constexpr uint16_t CHAR_SENSOR = 0x0100;
static constexpr uint16_t SERVICE_BATTERY = 0x180F;
static constexpr uint16_t CHAR_BATTERY_LEVEL = 0x2A19;
/// How long the sync waits for the live sensor data before disconnecting
static constexpr uint32_t SENSOR_WAIT_MS = 5000;

/// Timeout of a connection attempt plus one sync
static constexpr uint32_t SYNC_TIMEOUT_MS = 60000;
/// Timeout of a single request
static constexpr uint32_t STEP_TIMEOUT_MS = 5000;
/// The auth init is repeated until the clock is in pairing mode
static constexpr uint32_t PAIRING_RETRY_MS = 1000;
/// A failed sync is repeated after this delay
static constexpr uint32_t RETRY_DELAY_MS = 5 * 60 * 1000;
/// How often the UTC offset of the time source is compared with the one of the clock
static constexpr uint32_t SCHEDULE_INTERVAL_MS = 10000;
/// Changes of the settings are collected for this time and written at once (e.g. a time typed digit by digit)
static constexpr uint32_t CHANGE_DELAY_MS = 2000;
static constexpr uint32_t LOG_TOKEN_INTERVAL_MS = 30000;

// Scheduler ids
static constexpr uint32_t DEADLINE_ID = 0;
static constexpr uint32_t STEP_ID = 1;
static constexpr uint32_t PAIRING_RETRY_ID = 2;
static constexpr uint32_t RETRY_ID = 3;
static constexpr uint32_t SCHEDULE_ID = 4;
static constexpr uint32_t CHANGE_ID = 5;
static constexpr uint32_t LOG_TOKEN_ID = 6;

static int32_t current_offset_minutes() { return ESPTime::timezone_offset() / 60; }

void QingpingClock::setup() {
  // The clock is only connected while it is synced
  this->parent()->set_auto_connect(false);

  this->pref_ = global_preferences->make_preference<StoredToken>(this->preference_key_, true);
  if (this->token_from_yaml_) {
    this->token_valid_ = true;
  } else {
    StoredToken stored{};
    if (this->pref_.load(&stored)) {
      memcpy(this->token_.data(), stored.token, TOKEN_SIZE);
      this->token_valid_ =
          std::any_of(this->token_.begin(), this->token_.end(), [](uint8_t byte) { return byte != 0; });
    }
  }

  this->sync_pending_ = this->token_valid_;
  this->publish_status_(this->token_valid_ ? "Waiting for the time" : "Not paired");
  this->set_interval(SCHEDULE_ID, SCHEDULE_INTERVAL_MS, [this]() { this->check_schedule_(); });
  if (this->log_token_)
    this->set_interval(LOG_TOKEN_ID, LOG_TOKEN_INTERVAL_MS, [this]() { this->log_token_value_(); });
}

void QingpingClock::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Qingping clock:\n"
                "  Token: %s\n"
                "  Preference key: 0x%08" PRIX32 "\n"
                "  Pairing timeout: %" PRIu32 " ms\n"
                "  Set time: %s\n"
                "  Max retries: %" PRId32 " (-1: forever)",
                this->token_from_yaml_
                    ? LOG_STR_LITERAL("YAML")
                    : (this->token_valid_ ? LOG_STR_LITERAL("paired") : LOG_STR_LITERAL("not paired")),
                this->preference_key_, this->pairing_timeout_, YESNO(this->set_time_), this->max_retries_);
  LOG_UPDATE_INTERVAL(this);
  LOG_TEXT_SENSOR("  ", "Status", this->status_text_sensor_);
  LOG_TEXT_SENSOR("  ", "Firmware version", this->firmware_version_text_sensor_);
  LOG_TEXT_SENSOR("  ", "Ringtone", this->ringtone_text_sensor_);
  LOG_SENSOR("  ", "Temperature", this->temperature_sensor_);
  LOG_SENSOR("  ", "Humidity", this->humidity_sensor_);
  LOG_SENSOR("  ", "Battery level", this->battery_level_sensor_);
}

void QingpingClock::update() { this->sync(); }

void QingpingClock::check_schedule_() {
  if (this->is_busy() || !this->token_valid_ || (this->set_time_ && !this->time_->now().is_valid()))
    return;
  if (this->sync_pending_) {
    // After boot, when the time was not valid yet, changes were made during a sync or the BLE client was in use
    this->sync();
    return;
  }
  if (this->set_time_ && this->synced_offset_valid_ && this->synced_offset_minutes_ != current_offset_minutes()) {
    ESP_LOGI(TAG, "UTC offset changed from %+" PRId32 " to %+" PRId32 " minutes", this->synced_offset_minutes_,
             current_offset_minutes());
    this->sync();
  }
}

void QingpingClock::sync() {
  // Every sync requested by the user, the update interval or a change starts counting the retries anew
  this->retry_count_ = 0;
  this->cancel_timeout(RETRY_ID);
  this->sync_();
}

void QingpingClock::sync_() {
  if (!this->token_valid_) {
    ESP_LOGW(TAG,
             "Not paired: press the pair button and hold the top button of the clock until the Bluetooth icon blinks");
    this->publish_status_("Not paired");
    return;
  }
  if (this->set_time_ && !this->time_->now().is_valid()) {
    // check_schedule_() syncs as soon as the time is valid
    ESP_LOGD(TAG, "Time not valid yet, sync postponed");
    this->sync_pending_ = true;
    return;
  }
  this->start_(false);
}

void QingpingClock::pair() {
  if (!this->token_valid_) {
    // A new token, stored in flash once the clock accepted it
    for (auto &byte : this->token_)
      byte = static_cast<uint8_t>(random_uint32());
  }
  this->start_(true);
}

void QingpingClock::set_config_bits(size_t index, uint8_t bits, uint8_t value) {
  ConfigPatch patch;
  patch.set(index, bits, value);
  this->apply_config_patch(patch);
}

void QingpingClock::set_config_number(uint8_t index, uint8_t mask, uint8_t width, uint8_t multiplier, float value) {
  const auto field = static_cast<uint32_t>(std::lround(value / multiplier));
  if (width == 1) {
    const auto shift = static_cast<uint8_t>(__builtin_ctz(mask));
    this->set_config_bits(index, mask, static_cast<uint8_t>(field << shift));
    return;
  }
  ConfigPatch patch;
  set_config_field(&patch, index, width, true, field);
  this->apply_config_patch(patch);
}

void QingpingClock::apply_config_patch(const ConfigPatch &patch) {
  // The new changes take precedence over the pending ones
  ConfigPatch merged = patch;
  merged.merge_under(this->pending_patch_);
  this->pending_patch_ = merged;
  this->schedule_changes_();
}

void QingpingClock::set_alarm_bits(size_t slot, size_t index, uint8_t bits, uint8_t value) {
  if (this->alarms_ == nullptr || slot >= ALARM_SLOTS)
    return;
  AlarmPatch patch;
  patch.set(index, bits, value);
  patch.merge_under(this->alarms_->pending[slot]);
  this->alarms_->pending[slot] = patch;
  this->schedule_changes_();
}

bool QingpingClock::changes_pending_() const {
  if (!this->pending_patch_.empty())
    return true;
  if (this->alarms_ == nullptr)
    return false;
  return std::any_of(this->alarms_->pending.begin(), this->alarms_->pending.end(),
                     [](const AlarmPatch &patch) { return !patch.empty(); });
}

void QingpingClock::schedule_changes_() {
  this->changes_settling_ = true;
  // Restarted with every change, so changes in quick succession are written by one sync
  this->set_timeout(CHANGE_ID, CHANGE_DELAY_MS, [this]() {
    this->changes_settling_ = false;
    if (this->is_busy()) {
      // Written by the next sync, which starts once the running one is finished
      this->sync_pending_ = true;
      return;
    }
    this->sync();
  });
}

void QingpingClock::test_volume() {
  this->test_volume_pending_ = true;
  if (this->is_busy() || this->changes_settling_) {
    // Played by the next sync, after the changes were written
    if (!this->changes_settling_)
      this->sync_pending_ = true;
    return;
  }
  this->sync();
}

void QingpingClock::preview_brightness(uint8_t level) {
  this->preview_brightness_value_ = level;
  this->preview_brightness_pending_ = true;
  if (this->is_busy() || this->changes_settling_) {
    // Sent by the next sync, after the changes were written
    if (!this->changes_settling_)
      this->sync_pending_ = true;
    return;
  }
  this->sync();
}

void QingpingClock::start_(bool pairing) {
  if (this->is_busy()) {
    ESP_LOGW(TAG, "Busy, request ignored");
    return;
  }
  if (this->parent()->state() != espbt::ClientState::IDLE) {
    if (pairing) {
      ESP_LOGW(TAG, "The BLE client is in use, pairing ignored");
      return;
    }
    // E.g. still disconnecting from the last sync: check_schedule_() syncs once the client is idle
    ESP_LOGD(TAG, "The BLE client is in use, sync postponed");
    this->sync_pending_ = true;
    return;
  }
  this->cancel_timeout(RETRY_ID);
  this->pairing_ = pairing;
  this->sync_pending_ = false;
  this->state_ = ClockState::CONNECTING;

  this->set_timeout(DEADLINE_ID, pairing ? this->pairing_timeout_ : SYNC_TIMEOUT_MS, [this]() {
    if (this->state_ == ClockState::CONNECTING) {
      this->fail_("Clock not found");
    } else if (this->state_ == ClockState::PAIRING) {
      this->fail_("Clock not in pairing mode");
    } else {
      this->fail_("Timed out");
    }
  });
  if (pairing) {
    ESP_LOGI(TAG, "Pairing: hold the top button of the clock until the Bluetooth icon blinks");
    this->publish_status_("Pairing: hold the top button of the clock");
  } else {
    ESP_LOGD(TAG, "Connecting");
    this->publish_status_("Connecting");
  }
  // The BLE client connects on the next advertisement of the clock
  this->parent()->set_auto_connect(true);
}

void QingpingClock::gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t gattc_if,
                                        esp_ble_gattc_cb_param_t *param) {
  if (this->state_ == ClockState::IDLE)
    return;

  switch (event) {
    case ESP_GATTC_OPEN_EVT: {
      if (param->open.status != ESP_GATT_OK) {
        // The client retries on the next advertisement until the deadline expires
        ESP_LOGW(TAG, "Connection failed, status %d, retrying", param->open.status);
      }
      break;
    }

    case ESP_GATTC_SEARCH_CMPL_EVT: {
      if (this->state_ != ClockState::CONNECTING)
        break;
      if (!this->find_handles_(gattc_if)) {
        this->fail_("Qingping service not found");
        break;
      }
      this->state_ = ClockState::ENABLING_NOTIFY;
      this->notifications_pending_ = 2;
      this->sensor_received_ = false;
      if (this->parent()->register_for_notify(this->handle_ack_) != ESP_OK ||
          this->parent()->register_for_notify(this->handle_config_read_) != ESP_OK) {
        this->fail_("Enabling notifications failed");
        break;
      }
      if (this->handle_sensor_ != 0) {
        if (this->parent()->register_for_notify(this->handle_sensor_) == ESP_OK) {
          this->notifications_pending_++;
        } else {
          ESP_LOGW(TAG, "Enabling the live sensor data failed");
        }
      }
      this->arm_step_timeout_("Enabling notifications timed out");
      break;
    }

    case ESP_GATTC_REG_FOR_NOTIFY_EVT: {
      // The BLE client writes the descriptors, the GATT cache may be released once both are registered
      if (this->state_ == ClockState::ENABLING_NOTIFY && param->reg_for_notify.handle == this->handle_config_read_)
        this->node_state = espbt::ClientState::ESTABLISHED;
      break;
    }

    case ESP_GATTC_WRITE_DESCR_EVT: {
      if (this->state_ != ClockState::ENABLING_NOTIFY)
        break;
      if (param->write.status != ESP_GATT_OK) {
        this->fail_("Enabling notifications failed");
        break;
      }
      if (--this->notifications_pending_ == 0)
        this->on_ready_();
      break;
    }

    case ESP_GATTC_WRITE_CHAR_EVT: {
      if (param->write.status != ESP_GATT_OK) {
        ESP_LOGW(TAG, "Write to handle 0x%04X rejected, status %d", param->write.handle, param->write.status);
        // While pairing the clock drops the connection after about 45 s, a write shortly before is rejected
        if (!this->pairing_)
          this->fail_("The clock rejected a write");
      }
      break;
    }

    case ESP_GATTC_NOTIFY_EVT: {
      const uint8_t *data = param->notify.value;
      const uint16_t len = param->notify.value_len;
      char hex_buf[format_hex_pretty_size(CONFIG_SIZE)];
      ESP_LOGV(TAG, "Notification from handle 0x%04X: %s", param->notify.handle,
               format_hex_pretty_to(hex_buf, data, std::min<size_t>(len, CONFIG_SIZE), '.'));

      uint8_t cmd = 0;
      uint8_t status = 0;
      if (param->notify.handle == this->handle_ack_) {
        char version[FIRMWARE_VERSION_SIZE];
        if (parse_ack(data, len, &cmd, &status) && this->state_ == ClockState::WRITING_ALARMS && cmd == CMD_SET_ALARM) {
          this->on_alarm_ack_(status);
        } else if (parse_ack(data, len, &cmd, &status)) {
          this->on_ack_(cmd, status);
        } else if (this->state_ == ClockState::READING_FIRMWARE &&
                   parse_firmware_frame(data, len, version, sizeof(version))) {
          this->cancel_timeout(STEP_ID);
          ESP_LOGI(TAG, "Firmware version: %s", version);
          this->firmware_version_read_ = true;
          PUBLISH_STATE(this->firmware_version_text_sensor_, version);
          this->next_step_();
        }
      } else if (this->handle_sensor_ != 0 && param->notify.handle == this->handle_sensor_) {
        this->on_sensor_frame_(data, len);
      } else if (param->notify.handle == this->handle_config_read_) {
        if (is_config_frame(data, len)) {
          this->on_config_(data, len);
        } else if (this->state_ == ClockState::READING_ALARMS || this->state_ == ClockState::VERIFYING_ALARMS) {
          this->on_alarms_frame_(data, len);
        } else if (parse_ack(data, len, &cmd, &status) && this->state_ == ClockState::WRITING_ALARMS &&
                   cmd == CMD_SET_ALARM) {
          this->on_alarm_ack_(status);
        } else if (parse_ack(data, len, &cmd, &status) && this->state_ == ClockState::TESTING_VOLUME &&
                   cmd == CMD_TEST_TONE) {
          this->cancel_timeout(STEP_ID);
          if (status != STATUS_OK) {
            ESP_LOGW(TAG, "Playing the test tone failed: %s", status_to_string(status).data());
          }
          this->next_step_();
        } else if (parse_ack(data, len, &cmd, &status) && this->state_ == ClockState::PREVIEWING_BRIGHTNESS &&
                   cmd == CMD_PREVIEW_BRIGHTNESS) {
          this->cancel_timeout(STEP_ID);
          if (status != STATUS_OK) {
            ESP_LOGW(TAG, "Setting the display brightness failed: %s", status_to_string(status).data());
          }
          this->next_step_();
        } else if (parse_ack(data, len, &cmd, &status) && this->state_ == ClockState::WRITING_CONFIG) {
          // The settings were written
          if (status != STATUS_OK) {
            ESP_LOGW(TAG, "Writing the settings failed: %s", status_to_string(status).data());
            this->fail_("Writing the settings failed");
            break;
          }
          this->request_config_(ClockState::VERIFYING_CONFIG);
        }
      }
      break;
    }

    case ESP_GATTC_READ_CHAR_EVT: {
      if (this->state_ != ClockState::READING_BATTERY || param->read.handle != this->handle_battery_)
        break;
      this->cancel_timeout(STEP_ID);
      uint8_t level = 0;
      if (param->read.status == ESP_GATT_OK && parse_battery_level(param->read.value, param->read.value_len, &level)) {
        ESP_LOGD(TAG, "Battery level: %u %%", level);
        this->battery_level_sensor_->publish_state(level);
      } else {
        ESP_LOGW(TAG, "Reading the battery level failed, status %d", param->read.status);
      }
      this->next_step_();
      break;
    }

    case ESP_GATTC_DISCONNECT_EVT: {
      if (this->state_ == ClockState::CONNECTING)
        break;
      if (this->pairing_ && this->state_ <= ClockState::PAIRING) {
        // The clock drops an unauthenticated connection after about 45 s: reconnect until the pairing times out
        ESP_LOGD(TAG, "The clock disconnected, reconnecting");
        this->cancel_timeout(STEP_ID);
        this->cancel_timeout(PAIRING_RETRY_ID);
        this->state_ = ClockState::CONNECTING;
        break;
      }
      this->fail_("The clock disconnected");
      break;
    }

    default:
      break;
  }
}

bool QingpingClock::find_handles_(esp_gatt_if_t gattc_if) {
  const auto service = espbt::ESPBTUUID::from_raw(SERVICE_UUID);
  auto find = [&](uint16_t uuid, uint16_t *handle) {
    auto *chr = this->parent()->get_characteristic(service, espbt::ESPBTUUID::from_uint16(uuid));
    if (chr == nullptr) {
      ESP_LOGW(TAG, "Characteristic 0x%04X not found", uuid);
      return false;
    }
    *handle = chr->handle;
    return true;
  };
  bool ok = find(CHAR_COMMAND, &this->handle_command_);
  ok &= find(CHAR_ACK, &this->handle_ack_);
  ok &= find(CHAR_CONFIG_WRITE, &this->handle_config_write_);
  ok &= find(CHAR_CONFIG_READ, &this->handle_config_read_);
  this->handle_sensor_ = 0;
  this->handle_battery_ = 0;
  if (ok && this->battery_level_sensor_ != nullptr) {
    // Looked up now: the BLE client releases the services once the connection is established
    auto *chr = this->parent()->get_characteristic(espbt::ESPBTUUID::from_uint16(SERVICE_BATTERY),
                                                   espbt::ESPBTUUID::from_uint16(CHAR_BATTERY_LEVEL));
    if (chr != nullptr) {
      this->handle_battery_ = chr->handle;
    } else {
      ESP_LOGW(TAG, "Battery level characteristic not found");
    }
  }
  if (ok && this->sensors_used_() && !find(CHAR_SENSOR, &this->handle_sensor_)) {
    // Not fatal, the clock is set anyway
    this->handle_sensor_ = 0;
  }
  return ok;
}

void QingpingClock::on_ready_() {
  this->cancel_timeout(STEP_ID);
  if (this->pairing_) {
    this->state_ = ClockState::PAIRING;
    this->send_auth_(CMD_AUTH_INIT);
  } else {
    this->state_ = ClockState::AUTHENTICATING;
    this->send_auth_(CMD_AUTH_CONFIRM);
    this->arm_step_timeout_("No answer to the authentication");
  }
}

void QingpingClock::on_ack_(uint8_t cmd, uint8_t status) {
  ESP_LOGD(TAG, "Acknowledgement of command 0x%02X: %s", cmd, status_to_string(status).data());

  if (this->state_ == ClockState::PAIRING && cmd == CMD_AUTH_INIT) {
    if (status == STATUS_PAIRING_MODE_REQUIRED) {
      // The clock is not in pairing mode yet
      this->set_timeout(PAIRING_RETRY_ID, PAIRING_RETRY_MS, [this]() {
        if (this->state_ == ClockState::PAIRING)
          this->send_auth_(CMD_AUTH_INIT);
      });
      return;
    }
    if (status != STATUS_OK) {
      this->fail_(status_to_string(status).data());
      return;
    }
    ESP_LOGI(TAG, "The clock stored the token");
    this->state_ = ClockState::AUTHENTICATING;
    this->send_auth_(CMD_AUTH_CONFIRM);
    this->arm_step_timeout_("No answer to the authentication");
    return;
  }

  if (this->state_ == ClockState::AUTHENTICATING && cmd == CMD_AUTH_CONFIRM) {
    this->cancel_timeout(STEP_ID);
    if (status != STATUS_OK) {
      ESP_LOGW(TAG, "Authentication failed: %s. Pair the clock again.", status_to_string(status).data());
      // Not retried, the token does not change by itself
      this->fail_(status_to_string(status).data(), false);
      return;
    }
    if (this->pairing_ && !this->token_valid_) {
      // Store a generated token only once the clock accepted it
      StoredToken stored{};
      memcpy(stored.token, this->token_.data(), TOKEN_SIZE);
      this->pref_.save(&stored);
      global_preferences->sync();
      this->token_valid_ = true;
    }
    this->step_ = SyncStep::BATTERY;
    this->next_step_();
    return;
  }

  if (this->state_ == ClockState::SETTING_TIME && cmd == CMD_SET_TIME) {
    this->cancel_timeout(STEP_ID);
    if (status != STATUS_OK) {
      this->fail_("Setting the time failed");
      return;
    }
    this->next_step_();
  }
}

void QingpingClock::send_auth_(uint8_t cmd) {
  const auto frame = build_auth_frame(cmd, this->token_);
  this->write_(this->handle_command_, frame.data(), frame.size());
}

void QingpingClock::next_step_() {
  this->cancel_timeout(STEP_ID);
  while (this->step_ != SyncStep::DONE) {
    const SyncStep step = this->step_;
    this->step_ = static_cast<SyncStep>(static_cast<uint8_t>(step) + 1);
    if (this->start_step_(step))
      return;  // The answer (or the timeout of an optional step) calls next_step_() again
  }
  this->finish_();
}

bool QingpingClock::start_step_(SyncStep step) {
  switch (step) {
    case SyncStep::BATTERY: {
      if (this->handle_battery_ == 0)
        return false;
      this->state_ = ClockState::READING_BATTERY;
      auto status = esp_ble_gattc_read_char(this->parent()->get_gattc_if(), this->parent()->get_conn_id(),
                                            this->handle_battery_, ESP_GATT_AUTH_REQ_NONE);
      if (status != ESP_OK) {
        ESP_LOGW(TAG, "Reading the battery level failed, error %d", status);
        return false;
      }
      this->arm_optional_step_timeout_("No answer to the battery level request");
      return true;
    }

    case SyncStep::FIRMWARE:
      // Once per boot: the firmware changes only with an update in the app
      if (this->firmware_version_text_sensor_ == nullptr || this->firmware_version_read_)
        return false;
      this->state_ = ClockState::READING_FIRMWARE;
      this->write_(this->handle_command_, FIRMWARE_REQUEST.data(), FIRMWARE_REQUEST.size());
      this->arm_optional_step_timeout_("No answer to the firmware version request");
      return true;

    case SyncStep::TIME: {
      if (!this->set_time_)
        return false;
      const uint32_t timestamp = this->time_->now().timestamp;
      ESP_LOGD(TAG, "Setting the time to %" PRIu32, timestamp);
      this->state_ = ClockState::SETTING_TIME;
      const auto frame = build_time_frame(timestamp);
      this->write_(this->handle_command_, frame.data(), frame.size());
      this->arm_step_timeout_("No answer to the time");
      return true;
    }

    case SyncStep::SETTINGS:
      this->request_config_(ClockState::READING_CONFIG);
      return true;

    case SyncStep::ALARMS:
      if (this->alarms_ == nullptr)
        return false;
      this->state_ = ClockState::READING_ALARMS;
      this->alarm_slot_ = 0;
      this->write_(this->handle_config_write_, ALARMS_REQUEST.data(), ALARMS_REQUEST.size());
      this->arm_step_timeout_("Reading the alarms timed out");
      return true;

    case SyncStep::PREVIEW_BRIGHTNESS: {
      if (!this->preview_brightness_pending_)
        return false;
      this->preview_brightness_pending_ = false;
      ESP_LOGI(TAG, "Setting the display brightness to %u %%", this->preview_brightness_value_ * 10);
      this->state_ = ClockState::PREVIEWING_BRIGHTNESS;
      const auto frame = build_brightness_preview_frame(this->preview_brightness_value_);
      this->write_(this->handle_config_write_, frame.data(), frame.size());
      this->arm_optional_step_timeout_("No answer to the brightness preview");
      return true;
    }

    case SyncStep::TEST_VOLUME: {
      if (!this->test_volume_pending_)
        return false;
      this->test_volume_pending_ = false;
      ESP_LOGI(TAG, "Playing the test tone at volume %u", this->volume_);
      this->state_ = ClockState::TESTING_VOLUME;
      const auto frame = build_test_tone_frame(this->volume_);
      this->write_(this->handle_config_write_, frame.data(), frame.size());
      this->arm_optional_step_timeout_("No answer to the test tone");
      return true;
    }

    case SyncStep::SENSORS:
      // The clock pushes the live sensor data about a second after the authentication
      if (this->handle_sensor_ == 0 || this->sensor_received_)
        return false;
      this->state_ = ClockState::WAITING_SENSORS;
      this->set_timeout(STEP_ID, SENSOR_WAIT_MS, [this]() {
        ESP_LOGW(TAG, "No live sensor data received");
        this->next_step_();
      });
      return true;

    case SyncStep::DONE:
      break;
  }
  return false;
}

void QingpingClock::arm_optional_step_timeout_(const char *message) {
  // Not fatal, the clock is set anyway
  this->set_timeout(STEP_ID, STEP_TIMEOUT_MS, [this, message]() {
    ESP_LOGW(TAG, "%s", message);
    this->next_step_();
  });
}

void QingpingClock::request_config_(ClockState next) {
  this->state_ = next;
  this->write_(this->handle_config_write_, CONFIG_REQUEST.data(), CONFIG_REQUEST.size());
  this->arm_step_timeout_("Reading the settings timed out");
}

void QingpingClock::on_config_(const uint8_t *data, uint16_t len) {
  if (len > CONFIG_VOLUME)
    this->volume_ = data[CONFIG_VOLUME];
  uint32_t signature = 0;
  if (this->ringtone_text_sensor_ != nullptr && config_field(data, len, CONFIG_RINGTONE, 4, false, &signature)) {
    char name[24];
    ringtone_name(signature, name, sizeof(name));
    PUBLISH_STATE(this->ringtone_text_sensor_, name);
  }
  if (this->state_ == ClockState::READING_CONFIG) {
    this->cancel_timeout(STEP_ID);
    this->publish_config_(data, len);
    this->write_config_(data, len);
    return;
  }

  if (this->state_ == ClockState::VERIFYING_CONFIG) {
    this->cancel_timeout(STEP_ID);
    this->publish_config_(data, len);
    if (!config_matches(data, len, this->writing_patch_())) {
      ESP_LOGW(TAG, "The clock did not take over the settings");
      // The clock rejected the values (e.g. a ringtone which is not stored in the clock): not repeated
      this->writing_changes_ = ConfigPatch{};
      this->fail_("The clock rejected the settings");
      return;
    }
    this->writing_changes_ = ConfigPatch{};
    this->next_step_();
  }
}

void QingpingClock::on_alarms_frame_(const uint8_t *data, uint16_t len) {
  size_t last_slot = 0;
  if (!parse_alarms_frame(data, len, &this->alarms_->table, &last_slot))
    return;
  // The packets arrive in order, the last one holds slot 15
  if (last_slot + 1 >= ALARM_SLOTS) {
    this->cancel_timeout(STEP_ID);
    this->on_alarms_read_();
  }
}

void QingpingClock::on_alarms_read_() {
#ifdef USE_QINGPING_CLOCK_ALARMS_PUBLISHER
  if (this->alarms_publisher_ != nullptr)
    this->alarms_publisher_(this->alarms_->table);
#endif

  if (this->state_ == ClockState::READING_ALARMS) {
    if (!this->changes_settling_) {
      for (size_t slot = 0; slot < ALARM_SLOTS; slot++) {
        this->alarms_->writing[slot].merge_under(this->alarms_->pending[slot]);
        this->alarms_->pending[slot] = AlarmPatch{};
      }
    }
    this->alarms_written_ = false;
    this->write_next_alarm_(0);
    return;
  }

  // VERIFYING_ALARMS
  for (size_t slot = 0; slot < ALARM_SLOTS; slot++) {
    if (!alarm_matches(this->alarms_->table[slot], this->alarms_->writing[slot])) {
      ESP_LOGW(TAG, "The clock did not take over alarm %u", static_cast<unsigned>(slot));
      // Rejected values are not repeated
      this->alarms_->writing = AlarmPatches{};
      this->fail_("The clock rejected an alarm");
      return;
    }
  }
  this->alarms_->writing = AlarmPatches{};
  this->next_step_();
}

void QingpingClock::write_next_alarm_(size_t slot) {
  for (; slot < ALARM_SLOTS; slot++) {
    const auto &patch = this->alarms_->writing[slot];
    if (patch.empty() || alarm_matches(this->alarms_->table[slot], patch))
      continue;
    const auto entry = apply_alarm_patch(this->alarms_->table[slot], patch);
    ESP_LOGI(TAG, "Writing alarm %u: %s %02u:%02u, days 0x%02X, snooze %s", static_cast<unsigned>(slot),
             entry[ALARM_ENABLED] == 1 ? LOG_STR_LITERAL("on") : LOG_STR_LITERAL("off"), entry[ALARM_HOUR],
             entry[ALARM_MINUTE], entry[ALARM_DAYS], ONOFF(entry[ALARM_SNOOZE] == 1));
    this->state_ = ClockState::WRITING_ALARMS;
    this->alarm_slot_ = slot;
    this->alarms_written_ = true;
    const auto frame = build_alarm_frame(static_cast<uint8_t>(slot), entry);
    this->write_(this->handle_config_write_, frame.data(), frame.size());
    this->arm_step_timeout_("Writing an alarm timed out");
    return;
  }

  if (this->alarms_written_) {
    this->state_ = ClockState::VERIFYING_ALARMS;
    this->write_(this->handle_config_write_, ALARMS_REQUEST.data(), ALARMS_REQUEST.size());
    this->arm_step_timeout_("Reading the alarms timed out");
    return;
  }
  this->alarms_->writing = AlarmPatches{};
  this->next_step_();
}

void QingpingClock::on_alarm_ack_(uint8_t status) {
  this->cancel_timeout(STEP_ID);
  if (status != STATUS_OK) {
    ESP_LOGW(TAG, "Writing alarm %u failed: %s", static_cast<unsigned>(this->alarm_slot_),
             status_to_string(status).data());
    this->alarms_->writing = AlarmPatches{};
    this->fail_("The clock rejected an alarm");
    return;
  }
  this->write_next_alarm_(this->alarm_slot_ + 1);
}

void QingpingClock::write_config_(const uint8_t *config, uint16_t len) {
  const int32_t offset = current_offset_minutes();
  if (!this->changes_settling_) {
    // Changes still being made are left for the next sync
    this->writing_changes_.merge_under(this->pending_patch_);
    this->pending_patch_ = ConfigPatch{};
  }
  this->writing_offset_ = offset;
  const ConfigPatch patch = this->writing_patch_();

  if (config_matches(config, len, patch)) {
    this->writing_changes_ = ConfigPatch{};
    this->next_step_();
    return;
  }

  const int32_t clock_offset = config_timezone_offset(config, len);
  if (this->set_time_ && clock_offset != offset) {
    ESP_LOGI(TAG, "Changing the UTC offset of the clock from %+" PRId32 " to %+" PRId32 " minutes", clock_offset,
             offset);
  }
  if (!this->writing_changes_.empty()) {
    ESP_LOGI(TAG, "Writing the changed settings");
  }
  this->state_ = ClockState::WRITING_CONFIG;
  const auto frame = build_config_frame(config, len, patch);
  this->write_(this->handle_config_write_, frame.data(), frame.size());
  this->arm_step_timeout_("Writing the settings timed out");
}

void QingpingClock::publish_config_(const uint8_t *config, uint16_t len) {
#ifdef USE_QINGPING_CLOCK_CONFIG_PUBLISHER
  // is_config_frame() checked CONFIG_MIN_SIZE
  if (this->config_publisher_ != nullptr)
    this->config_publisher_(std::span<const uint8_t>(config, len));
#endif
}

ConfigPatch QingpingClock::writing_patch_() const {
  ConfigPatch patch = this->writing_changes_;
  if (this->set_time_)
    set_timezone(&patch, this->writing_offset_);
  return patch;
}

void QingpingClock::write_(uint16_t handle, const uint8_t *data, uint16_t len) {
  // esp_ble_gattc_write_char() takes a mutable buffer; the longest frame is the settings frame
  uint8_t buf[CONFIG_SIZE];
  if (len > sizeof(buf)) {
    ESP_LOGE(TAG, "Frame of %u bytes exceeds the write buffer", len);
    this->fail_("Writing to the clock failed");
    return;
  }
  memcpy(buf, data, len);
  char hex_buf[format_hex_pretty_size(CONFIG_SIZE)];
  if (is_auth_frame(buf, len)) {
    // The token is a secret, verbose logs are shared in bug reports
    ESP_LOGV(TAG, "Writing to handle 0x%04X: %s.<token>", handle, format_hex_pretty_to(hex_buf, buf, 2, '.'));
  } else {
    ESP_LOGV(TAG, "Writing to handle 0x%04X: %s", handle, format_hex_pretty_to(hex_buf, buf, len, '.'));
  }
  auto status = esp_ble_gattc_write_char(this->parent()->get_gattc_if(), this->parent()->get_conn_id(), handle, len,
                                         buf, ESP_GATT_WRITE_TYPE_RSP, ESP_GATT_AUTH_REQ_NONE);
  if (status != ESP_OK) {
    ESP_LOGW(TAG, "Write to handle 0x%04X failed, error %d", handle, status);
    this->fail_("Writing to the clock failed");
  }
}

void QingpingClock::arm_step_timeout_(const char *message) {
  this->set_timeout(STEP_ID, STEP_TIMEOUT_MS, [this, message]() { this->fail_(message); });
}

void QingpingClock::on_sensor_frame_(const uint8_t *data, uint16_t len) {
  float temperature = 0;
  float humidity = 0;
  if (!parse_sensor_frame(data, len, &temperature, &humidity))
    return;
  this->sensor_received_ = true;
  ESP_LOGD(TAG, "Live sensor data: %.2f °C, %.2f %%", temperature, humidity);
  if (this->temperature_sensor_ != nullptr)
    this->temperature_sensor_->publish_state(temperature);
  if (this->humidity_sensor_ != nullptr)
    this->humidity_sensor_->publish_state(humidity);
  if (this->state_ == ClockState::WAITING_SENSORS)
    this->next_step_();
}

void QingpingClock::finish_() {
  this->retry_count_ = 0;
  const int32_t offset = current_offset_minutes();
  if (this->set_time_) {
    this->synced_offset_minutes_ = offset;
    this->synced_offset_valid_ = true;
  }
  this->state_ = ClockState::IDLE;
  this->pairing_ = false;
  this->cancel_timeout(DEADLINE_ID);
  this->cancel_timeout(STEP_ID);
  this->cancel_timeout(PAIRING_RETRY_ID);
  this->stop_client_();
  // Changes requested during the sync are written by the next one
  this->sync_pending_ = this->changes_pending_() && !this->changes_settling_;

  // "Synced 2026-12-13 15:40 (UTC+01:00)", "Settings synced 2026-12-13 15:40" if the time was not touched
  char status[48];
  const auto now = this->time_->now();
  int pos = snprintf(status, sizeof(status), "%s", this->set_time_ ? "Synced" : "Settings synced");
  if (now.is_valid()) {
    pos += snprintf(status + pos, sizeof(status) - pos, " %04u-%02u-%02u %02u:%02u", now.year, now.month,
                    now.day_of_month, now.hour, now.minute);
    if (this->set_time_) {
      snprintf(status + pos, sizeof(status) - pos, " (UTC%c%02" PRId32 ":%02" PRId32 ")", offset < 0 ? '-' : '+',
               std::abs(offset) / 60, std::abs(offset) % 60);
    }
  }
  ESP_LOGI(TAG, "%s", status);
  this->publish_status_(status);
}

void QingpingClock::fail_(const char *message, bool retry) {
  const bool pairing = this->pairing_;
  ESP_LOGW(TAG, "%s failed: %s", pairing ? LOG_STR_LITERAL("Pairing") : LOG_STR_LITERAL("Sync"), message);
  this->state_ = ClockState::IDLE;
  this->pairing_ = false;
  this->cancel_timeout(DEADLINE_ID);
  this->cancel_timeout(STEP_ID);
  this->cancel_timeout(PAIRING_RETRY_ID);
  this->stop_client_();
  this->publish_status_(message);
  // Changes which were not written are kept for the next sync, newer changes take precedence
  this->pending_patch_.merge_under(this->writing_changes_);
  this->writing_changes_ = ConfigPatch{};
  if (this->alarms_ != nullptr) {
    for (size_t slot = 0; slot < ALARM_SLOTS; slot++)
      this->alarms_->pending[slot].merge_under(this->alarms_->writing[slot]);
    this->alarms_->writing = AlarmPatches{};
  }
  // A test tone or brightness preview later on would surprise
  this->test_volume_pending_ = false;
  this->preview_brightness_pending_ = false;

  if (!retry || pairing || !this->token_valid_)
    return;
  if (this->max_retries_ >= 0 && this->retry_count_ >= static_cast<uint32_t>(this->max_retries_)) {
    // Tried again with the next sync requested by the user, the update interval or a change
    ESP_LOGW(TAG, "Giving up after %" PRIu32 " retries", this->retry_count_);
    char status[64];
    snprintf(status, sizeof(status), "%s, gave up after %" PRIu32 " retries", message, this->retry_count_);
    this->publish_status_(status);
    return;
  }
  // A clock out of range or a lost connection: try again later
  this->retry_count_++;
  ESP_LOGD(TAG, "Retry %" PRIu32 " in %" PRIu32 " s", this->retry_count_, RETRY_DELAY_MS / 1000);
  this->set_timeout(RETRY_ID, RETRY_DELAY_MS, [this]() {
    // A retry keeps counting; a sync running meanwhile was requested anew and counts from zero anyway
    if (!this->is_busy())
      this->sync_();
  });
}

void QingpingClock::stop_client_() {
  this->parent()->set_auto_connect(false);
  if (this->parent()->state() != espbt::ClientState::IDLE)
    this->parent()->disconnect();
}

void QingpingClock::publish_status_(const char *status) { PUBLISH_STATE(this->status_text_sensor_, status); }

void QingpingClock::log_token_value_() {
  if (!this->token_valid_) {
    ESP_LOGW(TAG, "%s: No token yet, pair the clock first", this->parent()->address_str());
    return;
  }
  char token[format_hex_size(TOKEN_SIZE)];
  ESP_LOGW(TAG, "%s: Token %s (secret, remove log_token once you have copied it)", this->parent()->address_str(),
           format_hex_to(token, this->token_.data(), TOKEN_SIZE));
}

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
