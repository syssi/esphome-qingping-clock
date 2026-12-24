#include "qingping_protocol.h"

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace esphome::qingping_clock {

static constexpr uint8_t AUTH_PREFIX = 0x11;
static constexpr uint8_t TIME_PREFIX = 0x05;
static constexpr uint8_t ACK_PREFIX = 0x04;
static constexpr uint8_t ACK_MARKER = 0xFF;
static constexpr uint8_t CONFIG_PREFIX = 0x13;
static constexpr uint8_t CONFIG_READ = 0x02;
static constexpr uint8_t CONFIG_WRITE = 0x01;
static constexpr int32_t TIMEZONE_STEP_MINUTES = 6;
static constexpr uint8_t FIRMWARE_COMMAND = 0x0D;

AuthFrame build_auth_frame(uint8_t cmd, const Token &token) {
  AuthFrame frame{};
  frame[0] = AUTH_PREFIX;
  frame[1] = cmd;
  memcpy(frame.data() + 2, token.data(), TOKEN_SIZE);
  return frame;
}

bool is_auth_frame(const uint8_t *data, size_t len) { return len == AUTH_FRAME_SIZE && data[0] == AUTH_PREFIX; }

TimeFrame build_time_frame(uint32_t utc_timestamp) {
  return {TIME_PREFIX,
          CMD_SET_TIME,
          static_cast<uint8_t>(utc_timestamp),
          static_cast<uint8_t>(utc_timestamp >> 8),
          static_cast<uint8_t>(utc_timestamp >> 16),
          static_cast<uint8_t>(utc_timestamp >> 24)};
}

bool parse_ack(const uint8_t *data, size_t len, uint8_t *cmd, uint8_t *status) {
  if (len < 5 || data[0] != ACK_PREFIX || data[1] != ACK_MARKER)
    return false;
  *cmd = data[2];
  *status = data[4];
  return true;
}

bool is_config_frame(const uint8_t *data, size_t len) {
  return len >= CONFIG_MIN_SIZE && data[0] == CONFIG_PREFIX && data[1] == CONFIG_READ;
}

int32_t config_timezone_offset(const uint8_t *config, size_t len) {
  if (!is_config_frame(config, len))
    return 0;
  const int32_t magnitude = config[CONFIG_TIMEZONE_MAGNITUDE] * TIMEZONE_STEP_MINUTES;
  return config[CONFIG_TIMEZONE_SIGN] != 0 ? magnitude : -magnitude;
}

static uint8_t timezone_magnitude(int32_t offset_minutes) {
  return static_cast<uint8_t>(std::abs(offset_minutes) / TIMEZONE_STEP_MINUTES);
}

void set_timezone(ConfigPatch *patch, int32_t offset_minutes) {
  patch->set(CONFIG_TIMEZONE_MAGNITUDE, 0xFF, timezone_magnitude(offset_minutes));
  patch->set(CONFIG_TIMEZONE_SIGN, 0xFF, offset_minutes >= 0 ? 1 : 0);
}

bool config_matches(const uint8_t *config, size_t len, const ConfigPatch &patch) {
  return is_config_frame(config, len) && patch.matches(config, len);
}

ConfigFrame build_config_frame(const uint8_t *config, size_t len, const ConfigPatch &patch) {
  ConfigFrame frame{};
  frame.fill(0xFF);
  memcpy(frame.data(), config, len < CONFIG_SIZE ? len : CONFIG_SIZE);
  frame[0] = CONFIG_PREFIX;
  frame[1] = CONFIG_WRITE;
  patch.apply(frame.data());
  return frame;
}

TestToneFrame build_test_tone_frame(uint8_t volume) { return {0x02, CMD_TEST_TONE, volume}; }

BrightnessPreviewFrame build_brightness_preview_frame(uint8_t level) { return {0x02, CMD_PREVIEW_BRIGHTNESS, level}; }

bool config_field(const uint8_t *config, size_t len, size_t index, size_t width, bool little_endian, uint32_t *value) {
  if (!is_config_frame(config, len) || width == 0 || width > 4 || index + width > len)
    return false;
  uint32_t result = 0;
  for (size_t i = 0; i < width; i++) {
    const size_t byte = little_endian ? index + width - 1 - i : index + i;
    result = (result << 8) | config[byte];
  }
  *value = result;
  return true;
}

void set_config_field(ConfigPatch *patch, size_t index, size_t width, bool little_endian, uint32_t value) {
  for (size_t i = 0; i < width && i < 4; i++) {
    const size_t byte = little_endian ? index + i : index + width - 1 - i;
    patch->set(byte, 0xFF, static_cast<uint8_t>(value >> (8 * i)));
  }
}

static constexpr uint8_t ALARMS_PREFIX = 0x11;
static constexpr uint8_t ALARMS_COMMAND = 0x06;
static constexpr uint8_t ALARM_PREFIX = 0x07;
static constexpr size_t ALARMS_HEADER_SIZE = 3;

bool alarm_empty(const AlarmEntry &entry) {
  return entry[ALARM_ENABLED] == 0xFF || entry[ALARM_HOUR] == 0xFF || entry[ALARM_MINUTE] == 0xFF;
}

bool parse_alarms_frame(const uint8_t *data, size_t len, AlarmTable *table, size_t *last_slot) {
  if (len < ALARMS_HEADER_SIZE + ALARM_ENTRY_SIZE || data[0] != ALARMS_PREFIX || data[1] != ALARMS_COMMAND)
    return false;
  size_t slot = data[2];
  // The first byte counts the bytes which follow it
  const size_t end = std::min<size_t>(len, 1u + data[0]);
  bool any = false;
  for (size_t offset = ALARMS_HEADER_SIZE; offset + ALARM_ENTRY_SIZE <= end && slot < ALARM_SLOTS;
       offset += ALARM_ENTRY_SIZE, slot++) {
    memcpy((*table)[slot].data(), data + offset, ALARM_ENTRY_SIZE);
    *last_slot = slot;
    any = true;
  }
  return any;
}

AlarmEntry apply_alarm_patch(const AlarmEntry &entry, const AlarmPatch &patch) {
  AlarmEntry result = alarm_empty(entry) ? AlarmEntry{0, 0, 0, 0, 0} : entry;
  patch.apply(result.data());
  return result;
}

bool alarm_matches(const AlarmEntry &entry, const AlarmPatch &patch) {
  if (alarm_empty(entry))
    return patch.empty();
  return patch.matches(entry.data(), entry.size());
}

AlarmFrame build_alarm_frame(uint8_t slot, const AlarmEntry &entry) {
  AlarmFrame frame{ALARM_PREFIX, CMD_SET_ALARM, slot};
  memcpy(frame.data() + 3, entry.data(), ALARM_ENTRY_SIZE);
  return frame;
}

static constexpr uint8_t SENSOR_PREFIX = 0x00;
static constexpr size_t SENSOR_FRAME_SIZE = 5;

bool parse_sensor_frame(const uint8_t *data, size_t len, float *temperature, float *humidity) {
  if (len < SENSOR_FRAME_SIZE || data[0] != SENSOR_PREFIX)
    return false;
  const auto raw_temperature = static_cast<int16_t>(data[1] | (data[2] << 8));
  const auto raw_humidity = static_cast<uint16_t>(data[3] | (data[4] << 8));
  *temperature = raw_temperature / 100.0f;
  *humidity = raw_humidity / 100.0f;
  return true;
}

bool parse_battery_level(const uint8_t *data, size_t len, uint8_t *level) {
  if (len < 1 || data[0] > 100)
    return false;
  *level = data[0];
  return true;
}

struct Ringtone {
  uint32_t signature;
  const char *name;
};

// The ringtones offered by the apps, downloaded and uploaded into the only audio slot of the clock
static constexpr Ringtone RINGTONES[] = {
    {0xFDC366A5, "Beep"},         {0x0961BB77, "Digital Ringtone"}, {0xBA2C2C8C, "Digital Ringtone 2"},
    {0xEA2D4C02, "Cuckoo"},       {0x791BACB3, "Telephone"},        {0x1D019FD6, "Exotic Guitar"},
    {0x6E70B659, "Lively Piano"}, {0x8F004886, "Story Piano"},      {0x26522519, "Forest Piano"},
    {0xDEADDEAD, "Custom"},       {0xBEEFBEEF, "Custom"},
};

void ringtone_name(uint32_t signature, char *name, size_t size) {
  if (size == 0)
    return;
  for (const auto &ringtone : RINGTONES) {
    if (ringtone.signature == signature) {
      snprintf(name, size, "%s", ringtone.name);
      return;
    }
  }
  snprintf(name, size, "%08" PRIX32, signature);
}

bool config_night_window(const uint8_t *config, size_t len, NightWindow *window) {
  if (!is_config_frame(config, len))
    return false;
  window->start_hour = config[CONFIG_NIGHT_START];
  window->start_minute = config[CONFIG_NIGHT_START + 1];
  window->end_hour = config[CONFIG_NIGHT_END];
  window->end_minute = config[CONFIG_NIGHT_END + 1];
  return true;
}

bool night_window_enabled(const NightWindow &window) {
  static constexpr int32_t MINUTES_PER_DAY = 24 * 60;
  const int32_t start = window.start_hour * 60 + window.start_minute;
  const int32_t end = window.end_hour * 60 + window.end_minute;
  const int32_t length = ((end - start) % MINUTES_PER_DAY + MINUTES_PER_DAY) % MINUTES_PER_DAY;
  return length != 1;
}

void set_night_window(ConfigPatch *patch, const NightWindow &window) {
  patch->set(CONFIG_NIGHT_START, 0xFF, window.start_hour);
  patch->set(CONFIG_NIGHT_START + 1, 0xFF, window.start_minute);
  patch->set(CONFIG_NIGHT_END, 0xFF, window.end_hour);
  patch->set(CONFIG_NIGHT_END + 1, 0xFF, window.end_minute);
}

bool parse_firmware_frame(const uint8_t *data, size_t len, char *version, size_t version_size) {
  if (version_size == 0 || len < 3 || data[1] != FIRMWARE_COMMAND)
    return false;
  // The length byte counts the command byte and the version
  const size_t payload_len = data[0] - 1u;
  if (data[0] < 2 || len < 2 + payload_len)
    return false;
  size_t out = 0;
  for (size_t i = 0; i < payload_len && out + 1 < version_size; i++) {
    const uint8_t c = data[2 + i];
    if (c == 0x00 || c == 0xFF)
      break;
    if (c < 0x20 || c > 0x7E)
      return false;
    version[out++] = static_cast<char>(c);
  }
  version[out] = '\0';
  return out > 0;
}

StatusText status_to_string(uint8_t status) {
  const char *name = nullptr;
  switch (status) {
    case STATUS_OK:
      name = "OK";
      break;
    case STATUS_TOKEN_MISMATCH:
      name = "Token mismatch";
      break;
    case STATUS_INVALID_STATE:
      name = "Invalid state";
      break;
    case STATUS_PARAMETER_ERROR:
      name = "Parameter error";
      break;
    case STATUS_INVALID_LENGTH:
      name = "Invalid length";
      break;
    case STATUS_PAIRING_MODE_REQUIRED:
      name = "Pairing mode required";
      break;
    case STATUS_FLASH_WRITE_ERROR:
      name = "Flash write error";
      break;
    case STATUS_NOT_PAIRED:
      name = "Not paired";
      break;
    case STATUS_BUSY:
      name = "Busy";
      break;
    default:
      break;
  }
  StatusText text{};
  if (name != nullptr) {
    snprintf(text.data(), text.size(), "%s", name);
  } else {
    snprintf(text.data(), text.size(), "Unknown status 0x%02X", status);
  }
  return text;
}

}  // namespace esphome::qingping_clock
