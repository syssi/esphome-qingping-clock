#include "qingping_clock.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#include "esphome/core/time.h"

#ifdef USE_ESP32

#include <algorithm>
#include <cinttypes>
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

// Scheduler ids
static constexpr uint32_t DEADLINE_ID = 0;
static constexpr uint32_t STEP_ID = 1;
static constexpr uint32_t PAIRING_RETRY_ID = 2;
static constexpr uint32_t RETRY_ID = 3;
static constexpr uint32_t SCHEDULE_ID = 4;
static constexpr uint32_t CHANGE_ID = 5;

static int32_t current_offset_minutes() { return ESPTime::timezone_offset() / 60; }

void QingpingClock::setup() {
  // Without auto_connect the clock is only connected while it is synced
  if (!this->keep_connected_)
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
}

void QingpingClock::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Qingping clock:\n"
                "  Token: %s\n"
                "  Preference key: 0x%08" PRIX32 "\n"
                "  Pairing timeout: %" PRIu32 " ms\n"
                "  Set time: %s\n"
                "  Keep connected: %s",
                this->token_from_yaml_
                    ? LOG_STR_LITERAL("YAML")
                    : (this->token_valid_ ? LOG_STR_LITERAL("paired") : LOG_STR_LITERAL("not paired")),
                this->preference_key_, this->pairing_timeout_, YESNO(this->set_time_), YESNO(this->keep_connected_));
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
    // After boot, after a failure or when the time was not valid yet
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
  if (!this->token_valid_) {
    ESP_LOGW(TAG,
             "Not paired: press the pair button and hold the top button of the clock until the Bluetooth icon blinks");
    this->publish_status_("Not paired");
    return;
  }
  if (this->set_time_ && !this->time_->now().is_valid() && !this->connection_ready_) {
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

void QingpingClock::apply_config_patch(const ConfigPatch &patch) {
  // The new changes take precedence over the pending ones
  ConfigPatch merged = patch;
  merged.merge_under(this->pending_patch_);
  this->pending_patch_ = merged;
  this->schedule_changes_();
}

void QingpingClock::set_alarm_bits(size_t slot, size_t index, uint8_t bits, uint8_t value) {
  if (slot >= ALARM_SLOTS)
    return;
  AlarmPatch patch;
  patch.set(index, bits, value);
  patch.merge_under(this->pending_alarms_[slot]);
  this->pending_alarms_[slot] = patch;
  this->schedule_changes_();
}

bool QingpingClock::changes_pending_() const {
  if (!this->pending_patch_.empty())
    return true;
  return std::any_of(this->pending_alarms_.begin(), this->pending_alarms_.end(),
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

void QingpingClock::preview_ringtone() {
  this->preview_pending_ = true;
  if (this->is_busy() || this->changes_settling_) {
    // Played by the next sync, after the changes were written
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
  } else if (this->connection_ready_) {
    this->publish_status_("Syncing");
  } else {
    ESP_LOGD(TAG, "Connecting");
    this->publish_status_("Connecting");
  }

  if (this->connection_ready_) {
    // Kept connected (auto_connect or connected by hand): no connection setup needed
    ESP_LOGD(TAG, "Using the existing connection");
    this->on_ready_();
    return;
  }
  if (this->parent()->state() != espbt::ClientState::IDLE) {
    // Connecting already (auto_connect or by hand): continued once the services are discovered
    return;
  }
  // The BLE client connects on the next advertisement of the clock
  this->own_connection_ = !this->keep_connected_;
  this->parent()->set_auto_connect(true);
}

void QingpingClock::gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t gattc_if,
                                        esp_ble_gattc_cb_param_t *param) {
  switch (event) {
    case ESP_GATTC_OPEN_EVT: {
      if (this->state_ != ClockState::IDLE && param->open.status != ESP_GATT_OK) {
        // The client retries on the next advertisement until the deadline expires
        ESP_LOGW(TAG, "Connection failed, status %d, retrying", param->open.status);
      }
      break;
    }

    case ESP_GATTC_SEARCH_CMPL_EVT: {
      // A connection not requested by a sync (auto_connect or connected by hand) is taken over: it is
      // authenticated and synced, then kept open for the live sensor data and faster syncs
      this->adopting_ = this->state_ == ClockState::IDLE;
      if (this->state_ != ClockState::CONNECTING && !this->adopting_)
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
      if (--this->notifications_pending_ != 0)
        break;
      this->connection_ready_ = true;
      if (this->adopting_) {
        this->adopting_ = false;
        this->cancel_timeout(STEP_ID);
        this->state_ = ClockState::IDLE;
        ESP_LOGD(TAG, "Connected, syncing over the kept connection");
        this->sync();
        break;
      }
      this->on_ready_();
      break;
    }

    case ESP_GATTC_WRITE_CHAR_EVT: {
      if (this->state_ != ClockState::IDLE && param->write.status != ESP_GATT_OK) {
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
          this->send_time_();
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
        } else if (parse_ack(data, len, &cmd, &status) && this->state_ == ClockState::PREVIEWING &&
                   cmd == CMD_PREVIEW_RINGTONE) {
          this->cancel_timeout(STEP_ID);
          if (status != STATUS_OK) {
            ESP_LOGW(TAG, "Playing the ringtone failed: %s", status_to_string(status));
          }
          this->complete_();
        } else if (parse_ack(data, len, &cmd, &status) && this->state_ == ClockState::WRITING_CONFIG) {
          // The settings were written
          if (status != STATUS_OK) {
            ESP_LOGW(TAG, "Writing the settings failed: %s", status_to_string(status));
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
      this->read_firmware_();
      break;
    }

    case ESP_GATTC_DISCONNECT_EVT: {
      this->connection_ready_ = false;
      this->adopting_ = false;
      if (this->state_ == ClockState::IDLE) {
        ESP_LOGD(TAG, "The clock disconnected");
        this->own_connection_ = false;
        break;
      }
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
  ESP_LOGD(TAG, "Acknowledgement of command 0x%02X: %s", cmd, status_to_string(status));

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
      this->fail_(status_to_string(status));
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
      ESP_LOGW(TAG, "Authentication failed: %s. Pair the clock again.", status_to_string(status));
      // Not retried, the token does not change by itself
      this->fail_(status == STATUS_NOT_PAIRED ? "Not paired" : status_to_string(status), false);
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
    this->on_authenticated_();
    return;
  }

  if (this->state_ == ClockState::SETTING_TIME && cmd == CMD_SET_TIME) {
    this->cancel_timeout(STEP_ID);
    if (status != STATUS_OK) {
      this->fail_("Setting the time failed");
      return;
    }
    this->request_config_(ClockState::READING_CONFIG);
  }
}

void QingpingClock::send_auth_(uint8_t cmd) {
  const auto frame = build_auth_frame(cmd, this->token_);
  this->write_(this->handle_command_, frame.data(), frame.size());
}

void QingpingClock::on_authenticated_() {
  if (this->handle_battery_ == 0) {
    this->read_firmware_();
    return;
  }
  this->state_ = ClockState::READING_BATTERY;
  auto status = esp_ble_gattc_read_char(this->parent()->get_gattc_if(), this->parent()->get_conn_id(),
                                        this->handle_battery_, ESP_GATT_AUTH_REQ_NONE);
  if (status != ESP_OK) {
    ESP_LOGW(TAG, "Reading the battery level failed, error %d", status);
    this->read_firmware_();
    return;
  }
  this->set_timeout(STEP_ID, STEP_TIMEOUT_MS, [this]() {
    // Not fatal, the clock is set anyway
    ESP_LOGW(TAG, "No answer to the battery level request");
    this->read_firmware_();
  });
}

void QingpingClock::read_firmware_() {
  if (this->firmware_version_text_sensor_ == nullptr || this->firmware_version_read_) {
    this->send_time_();
    return;
  }
  // Once per boot: the firmware changes only with an update in the app
  this->state_ = ClockState::READING_FIRMWARE;
  this->write_(this->handle_command_, FIRMWARE_REQUEST.data(), FIRMWARE_REQUEST.size());
  this->set_timeout(STEP_ID, STEP_TIMEOUT_MS, [this]() {
    // Not fatal, the time is set anyway
    ESP_LOGW(TAG, "No answer to the firmware version request");
    this->send_time_();
  });
}

void QingpingClock::send_time_() {
  this->setting_time_ = this->set_time_ && this->time_->now().is_valid();
  if (!this->setting_time_) {
    if (this->set_time_) {
      // A kept connection is authenticated right away (the clock drops an unauthenticated connection after about
      // 45 s), the time is set by the next sync once it is valid
      ESP_LOGD(TAG, "Time not valid yet, the time is set later");
    }
    this->request_config_(ClockState::READING_CONFIG);
    return;
  }
  const uint32_t timestamp = this->time_->now().timestamp;
  ESP_LOGD(TAG, "Setting the time to %" PRIu32, timestamp);
  this->state_ = ClockState::SETTING_TIME;
  const auto frame = build_time_frame(timestamp);
  this->write_(this->handle_command_, frame.data(), frame.size());
  this->arm_step_timeout_("No answer to the time");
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
    this->config_callback_.call(data, len);
    this->write_config_(data, len);
    return;
  }

  if (this->state_ == ClockState::VERIFYING_CONFIG) {
    this->cancel_timeout(STEP_ID);
    this->config_callback_.call(data, len);
    if (!config_matches(data, len, this->writing_patch_)) {
      ESP_LOGW(TAG, "The clock did not take over the settings");
      // The clock rejected the values (e.g. a ringtone which is not stored in the clock): not repeated
      this->writing_changes_ = ConfigPatch{};
      this->fail_("The clock rejected the settings");
      return;
    }
    this->writing_changes_ = ConfigPatch{};
    this->on_config_done_();
  }
}

void QingpingClock::on_config_done_() {
  if (this->alarms_used_) {
    this->state_ = ClockState::READING_ALARMS;
    this->alarm_slot_ = 0;
    this->write_(this->handle_config_write_, ALARMS_REQUEST.data(), ALARMS_REQUEST.size());
    this->arm_step_timeout_("Reading the alarms timed out");
    return;
  }
  this->on_alarms_done_();
}

void QingpingClock::on_alarms_frame_(const uint8_t *data, uint16_t len) {
  size_t last_slot = 0;
  if (!parse_alarms_frame(data, len, &this->alarms_, &last_slot))
    return;
  // The packets arrive in order, the last one holds slot 15
  if (last_slot + 1 >= ALARM_SLOTS) {
    this->cancel_timeout(STEP_ID);
    this->on_alarms_read_();
  }
}

void QingpingClock::on_alarms_read_() {
  this->alarms_callback_.call(this->alarms_);

  if (this->state_ == ClockState::READING_ALARMS) {
    if (!this->changes_settling_) {
      for (size_t slot = 0; slot < ALARM_SLOTS; slot++) {
        this->writing_alarms_[slot].merge_under(this->pending_alarms_[slot]);
        this->pending_alarms_[slot] = AlarmPatch{};
      }
    }
    this->alarms_written_ = false;
    this->write_next_alarm_(0);
    return;
  }

  // VERIFYING_ALARMS
  for (size_t slot = 0; slot < ALARM_SLOTS; slot++) {
    if (!alarm_matches(this->alarms_[slot], this->writing_alarms_[slot])) {
      ESP_LOGW(TAG, "The clock did not take over alarm %u", static_cast<unsigned>(slot));
      // Rejected values are not repeated
      this->writing_alarms_ = AlarmPatches{};
      this->fail_("The clock rejected an alarm");
      return;
    }
  }
  this->writing_alarms_ = AlarmPatches{};
  this->on_alarms_done_();
}

void QingpingClock::write_next_alarm_(size_t slot) {
  for (; slot < ALARM_SLOTS; slot++) {
    const auto &patch = this->writing_alarms_[slot];
    if (patch.empty() || alarm_matches(this->alarms_[slot], patch))
      continue;
    const auto entry = apply_alarm_patch(this->alarms_[slot], patch);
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
  this->writing_alarms_ = AlarmPatches{};
  this->on_alarms_done_();
}

void QingpingClock::on_alarm_ack_(uint8_t status) {
  this->cancel_timeout(STEP_ID);
  if (status != STATUS_OK) {
    ESP_LOGW(TAG, "Writing alarm %u failed: %s", static_cast<unsigned>(this->alarm_slot_), status_to_string(status));
    this->writing_alarms_ = AlarmPatches{};
    this->fail_("The clock rejected an alarm");
    return;
  }
  this->write_next_alarm_(this->alarm_slot_ + 1);
}

void QingpingClock::on_alarms_done_() {
  if (!this->preview_pending_) {
    this->complete_();
    return;
  }
  this->preview_pending_ = false;
  ESP_LOGI(TAG, "Playing the ringtone at volume %u", this->volume_);
  this->state_ = ClockState::PREVIEWING;
  const auto frame = build_ringtone_preview_frame(this->volume_);
  this->write_(this->handle_config_write_, frame.data(), frame.size());
  this->set_timeout(STEP_ID, STEP_TIMEOUT_MS, [this]() {
    // Not fatal, the settings were written anyway
    ESP_LOGW(TAG, "No answer to the ringtone preview");
    this->complete_();
  });
}

void QingpingClock::write_config_(const uint8_t *config, uint16_t len) {
  const int32_t offset = current_offset_minutes();
  if (!this->changes_settling_) {
    // Changes still being made are left for the next sync
    this->writing_changes_.merge_under(this->pending_patch_);
    this->pending_patch_ = ConfigPatch{};
  }
  this->writing_patch_ = this->writing_changes_;
  if (this->setting_time_)
    this->writing_patch_.set_timezone(offset);

  if (config_matches(config, len, this->writing_patch_)) {
    this->writing_changes_ = ConfigPatch{};
    this->on_config_done_();
    return;
  }

  const int32_t clock_offset = config_timezone_offset(config, len);
  if (this->setting_time_ && clock_offset != offset) {
    ESP_LOGI(TAG, "Changing the UTC offset of the clock from %+" PRId32 " to %+" PRId32 " minutes", clock_offset,
             offset);
  }
  if (!this->writing_changes_.empty()) {
    ESP_LOGI(TAG, "Writing the changed settings");
  }
  this->state_ = ClockState::WRITING_CONFIG;
  const auto frame = build_config_frame(config, len, this->writing_patch_);
  this->write_(this->handle_config_write_, frame.data(), frame.size());
  this->arm_step_timeout_("Writing the settings timed out");
}

void QingpingClock::write_(uint16_t handle, const uint8_t *data, uint16_t len) {
  uint8_t buf[CONFIG_SIZE];
  memcpy(buf, data, std::min<size_t>(len, sizeof(buf)));
  char hex_buf[format_hex_pretty_size(CONFIG_SIZE)];
  ESP_LOGV(TAG, "Writing to handle 0x%04X: %s", handle, format_hex_pretty_to(hex_buf, buf, len, '.'));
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
  // Every second while the connection is kept open
  ESP_LOGV(TAG, "Live sensor data: %.2f °C, %.2f %%", temperature, humidity);
  if (this->temperature_sensor_ != nullptr)
    this->temperature_sensor_->publish_state(temperature);
  if (this->humidity_sensor_ != nullptr)
    this->humidity_sensor_->publish_state(humidity);
  if (this->state_ == ClockState::WAITING_SENSORS) {
    this->cancel_timeout(STEP_ID);
    this->finish_();
  }
}

void QingpingClock::complete_() {
  if (this->handle_sensor_ == 0 || this->sensor_received_) {
    this->finish_();
    return;
  }
  this->state_ = ClockState::WAITING_SENSORS;
  this->set_timeout(STEP_ID, SENSOR_WAIT_MS, [this]() {
    // Not fatal, the clock was set anyway
    ESP_LOGW(TAG, "No live sensor data received");
    this->finish_();
  });
}

void QingpingClock::finish_() {
  const int32_t offset = current_offset_minutes();
  if (this->setting_time_) {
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
  this->sync_pending_ =
      (this->changes_pending_() && !this->changes_settling_) || (this->set_time_ && !this->setting_time_);

  char status[48];
  const auto now = this->time_->now();
  if (!this->set_time_ && !now.is_valid()) {
    snprintf(status, sizeof(status), "Settings synced");
  } else if (!now.is_valid()) {
    snprintf(status, sizeof(status), "Synced");
  } else if (!this->set_time_) {
    // The time of the clock was not touched
    snprintf(status, sizeof(status), "Settings synced %04u-%02u-%02u %02u:%02u", now.year, now.month, now.day_of_month,
             now.hour, now.minute);
  } else {
    snprintf(status, sizeof(status), "Synced %04u-%02u-%02u %02u:%02u (UTC%c%02" PRId32 ":%02" PRId32 ")", now.year,
             now.month, now.day_of_month, now.hour, now.minute, offset < 0 ? '-' : '+', std::abs(offset) / 60,
             std::abs(offset) % 60);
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
  for (size_t slot = 0; slot < ALARM_SLOTS; slot++)
    this->pending_alarms_[slot].merge_under(this->writing_alarms_[slot]);
  this->writing_alarms_ = AlarmPatches{};
  // A preview later on would surprise
  this->preview_pending_ = false;

  if (retry && !pairing && this->token_valid_) {
    // A clock out of range or a lost connection: try again later
    this->set_timeout(RETRY_ID, RETRY_DELAY_MS, [this]() { this->sync_pending_ = true; });
  }
}

void QingpingClock::stop_client_() {
  // A connection kept by auto_connect or made by hand is left open
  if (this->keep_connected_ || !this->own_connection_)
    return;
  this->own_connection_ = false;
  this->parent()->set_auto_connect(false);
  if (this->parent()->state() != espbt::ClientState::IDLE)
    this->parent()->disconnect();
}

void QingpingClock::publish_status_(const char *status) { PUBLISH_STATE(this->status_text_sensor_, status); }

}  // namespace esphome::qingping_clock

#endif  // USE_ESP32
