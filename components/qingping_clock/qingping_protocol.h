#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

/// Frames of the Qingping clock protocol, without any Bluetooth access, so they run in the host unit tests as well.
/// See docs/PROTOCOL.md.
namespace esphome::qingping_clock {

static constexpr size_t TOKEN_SIZE = 16;
static constexpr size_t AUTH_FRAME_SIZE = 2 + TOKEN_SIZE;
static constexpr size_t TIME_FRAME_SIZE = 6;
static constexpr size_t CONFIG_SIZE = 20;
/// The clock answers the config request with at least this many bytes
static constexpr size_t CONFIG_MIN_SIZE = 15;

// Commands written to the command characteristic (0x0001), the second byte is echoed in the acknowledgement
static constexpr uint8_t CMD_AUTH_INIT = 0x01;     // 11 01 <token>: store the token (pairing mode only)
static constexpr uint8_t CMD_AUTH_CONFIRM = 0x02;  // 11 02 <token>: authenticate the connection
static constexpr uint8_t CMD_SET_TIME = 0x09;      // 05 09 <u32 LE UTC timestamp>

// Acknowledgement status, last byte of 04 ff <cmd> 00 <status>
static constexpr uint8_t STATUS_OK = 0x00;
static constexpr uint8_t STATUS_TOKEN_MISMATCH = 0x01;
static constexpr uint8_t STATUS_INVALID_STATE = 0x02;
static constexpr uint8_t STATUS_PARAMETER_ERROR = 0x04;
static constexpr uint8_t STATUS_INVALID_LENGTH = 0x05;
static constexpr uint8_t STATUS_PAIRING_MODE_REQUIRED = 0x06;
static constexpr uint8_t STATUS_FLASH_WRITE_ERROR = 0x07;
static constexpr uint8_t STATUS_NOT_PAIRED = 0x08;
static constexpr uint8_t STATUS_BUSY = 0x09;

/// Written to the command characteristic (0x0001) to request the firmware version, answered on 0x0002 with
/// 0b 0d <ASCII>
static constexpr std::array<uint8_t, 2> FIRMWARE_REQUEST = {0x01, 0x0D};
/// Size of a buffer which holds any firmware version, terminator included
static constexpr size_t FIRMWARE_VERSION_SIZE = 32;

/// Written to the config characteristic (0x000B) to play the test tone (a short scale, not the ringtone) at a
/// volume: 02 04 <volume>
static constexpr uint8_t CMD_TEST_TONE = 0x04;
using TestToneFrame = std::array<uint8_t, 3>;
TestToneFrame build_test_tone_frame(uint8_t volume);

/// Written to the config characteristic (0x000B) to set the display brightness live without changing the stored
/// settings: 02 03 <level>. The level is the brightness in 10 % steps (0-10, 0 turns the display off). The clock
/// keeps the value until it dims by its own schedule, it is not persisted.
static constexpr uint8_t CMD_PREVIEW_BRIGHTNESS = 0x03;
using BrightnessPreviewFrame = std::array<uint8_t, 3>;
BrightnessPreviewFrame build_brightness_preview_frame(uint8_t level);

/// Written to the config characteristic (0x000B) to request the settings, answered on 0x000C with 13 02 ...
static constexpr std::array<uint8_t, 2> CONFIG_REQUEST = {0x01, 0x02};

// Byte offsets of the settings frame (13 02 when read, 13 01 when written)
static constexpr size_t CONFIG_TIMEZONE_MAGNITUDE = 6;  // offset from UTC in 6 minute steps
static constexpr size_t CONFIG_VOLUME = 2;              // 1-5
static constexpr size_t CONFIG_ALARM_DURATION = 3;      // u16 little endian, seconds the alarm rings
static constexpr size_t CONFIG_FLAGS = 5;               // see FLAG_*
static constexpr size_t CONFIG_BACKLIGHT = 7;           // duration of the backlight in seconds
static constexpr size_t CONFIG_BRIGHTNESS = 8;          // high nibble: day, low nibble: night, in 10 % steps
static constexpr size_t CONFIG_NIGHT_START = 9;         // hour and minute the night brightness starts
static constexpr size_t CONFIG_NIGHT_END = 11;          // hour and minute the night brightness ends
static constexpr size_t CONFIG_TIMEZONE_SIGN = 13;      // 1: east of UTC (or UTC), 0: west of UTC
static constexpr size_t CONFIG_RINGTONE = 16;           // 4 byte signature of the ringtone

// Bits of the flags byte (CONFIG_FLAGS)
static constexpr uint8_t FLAG_ENGLISH = 0x01;     // language of the display: English when set, Chinese otherwise
static constexpr uint8_t FLAG_12H = 0x02;         // 12 hour format when set
static constexpr uint8_t FLAG_FAHRENHEIT = 0x04;  // temperature in °F when set
static constexpr uint8_t FLAG_ALARMS_OFF = 0x10;  // all alarms off when set

using Token = std::array<uint8_t, TOKEN_SIZE>;
using AuthFrame = std::array<uint8_t, AUTH_FRAME_SIZE>;
using TimeFrame = std::array<uint8_t, TIME_FRAME_SIZE>;
using ConfigFrame = std::array<uint8_t, CONFIG_SIZE>;

/// Changes of single bits of a block of N bytes. The block is read from the clock, the patch is applied and the
/// result is written back, so all bits outside of the mask keep the value of the clock. Bytes below FIRST (a frame
/// header) are never changed.
template<size_t N, size_t FIRST = 0> struct BytePatch {
  std::array<uint8_t, N> mask{};
  std::array<uint8_t, N> value{};

  /// Sets the bits of mask in byte index to the bits of value
  void set(size_t index, uint8_t bits, uint8_t bits_value) {
    if (index < FIRST || index >= N)
      return;
    this->mask[index] |= bits;
    this->value[index] = (this->value[index] & ~bits) | (bits_value & bits);
  }
  /// Takes over the bits of other which this patch does not change itself
  void merge_under(const BytePatch &other) {
    for (size_t i = 0; i < N; i++) {
      const uint8_t bits = other.mask[i] & ~this->mask[i];
      this->mask[i] |= bits;
      this->value[i] |= other.value[i] & bits;
    }
  }
  bool empty() const {
    for (uint8_t bits : this->mask) {
      if (bits != 0)
        return false;
    }
    return true;
  }
  /// Replaces the changed bits of the first N bytes
  void apply(uint8_t *bytes) const {
    for (size_t i = 0; i < N; i++)
      bytes[i] = (bytes[i] & ~this->mask[i]) | (this->value[i] & this->mask[i]);
  }
  /// Whether all changed bits hold their value already. A changed byte beyond len does not.
  bool matches(const uint8_t *bytes, size_t len) const {
    for (size_t i = 0; i < N; i++) {
      if (this->mask[i] == 0)
        continue;
      if (i >= len || (bytes[i] & this->mask[i]) != (this->value[i] & this->mask[i]))
        return false;
    }
    return true;
  }
};

/// Changes of the settings, the header (13 01/02) is never changed
using ConfigPatch = BytePatch<CONFIG_SIZE, 2>;

/// Sets the UTC offset (bytes CONFIG_TIMEZONE_MAGNITUDE and CONFIG_TIMEZONE_SIGN)
void set_timezone(ConfigPatch *patch, int32_t offset_minutes);

/// 11 <cmd> <token>, cmd is CMD_AUTH_INIT or CMD_AUTH_CONFIRM
AuthFrame build_auth_frame(uint8_t cmd, const Token &token);
/// A frame which contains the token, it must not be logged
bool is_auth_frame(const uint8_t *data, size_t len);

/// 05 09 <UTC timestamp, little endian>. The clock adds the timezone of its settings for the display.
TimeFrame build_time_frame(uint32_t utc_timestamp);

/// Parses an acknowledgement 04 ff <cmd> 00 <status>
bool parse_ack(const uint8_t *data, size_t len, uint8_t *cmd, uint8_t *status);

/// Whether the frame is the answer to CONFIG_REQUEST: 13 02 followed by the settings
bool is_config_frame(const uint8_t *data, size_t len);

/// The UTC offset of the settings frame in minutes
int32_t config_timezone_offset(const uint8_t *config, size_t len);

/// Whether the settings frame already holds all bits of the patch, so nothing has to be written
bool config_matches(const uint8_t *config, size_t len, const ConfigPatch &patch);

/// The settings frame to write (13 01 ...): the settings read from the clock with the patch applied. All other
/// settings (alarm duration, ringtone, ...) are written back unchanged. A short frame is padded with 0xFF.
ConfigFrame build_config_frame(const uint8_t *config, size_t len, const ConfigPatch &patch);

/// Reads a field of 1 to 4 bytes of the settings frame, little endian (numbers) or big endian (frame order,
/// signatures). Returns false if the frame is too short.
bool config_field(const uint8_t *config, size_t len, size_t index, size_t width, bool little_endian, uint32_t *value);
/// Changes a field of 1 to 4 bytes
void set_config_field(ConfigPatch *patch, size_t index, size_t width, bool little_endian, uint32_t value);

// Alarms: 16 slots of 5 bytes, read with ALARMS_REQUEST and written one by one with 07 05 <slot> <entry>
static constexpr size_t ALARM_SLOTS = 16;
static constexpr size_t ALARM_ENTRY_SIZE = 5;
static constexpr size_t ALARM_ENABLED = 0;  // 1: on, 0: off, ff: empty slot
static constexpr size_t ALARM_HOUR = 1;     // ff: empty slot
static constexpr size_t ALARM_MINUTE = 2;   // ff: empty slot
static constexpr size_t ALARM_DAYS = 3;     // bit 0: Monday ... bit 6: Sunday, 0: once
static constexpr size_t ALARM_SNOOZE = 4;   // 1: snooze on
static constexpr uint8_t CMD_SET_ALARM = 0x05;
/// Written to the config characteristic (0x000B), answered on 0x000C with 11 06 <first slot> <3 entries> per packet
static constexpr std::array<uint8_t, 2> ALARMS_REQUEST = {0x01, 0x06};

using AlarmEntry = std::array<uint8_t, ALARM_ENTRY_SIZE>;
using AlarmTable = std::array<AlarmEntry, ALARM_SLOTS>;
using AlarmFrame = std::array<uint8_t, 3 + ALARM_ENTRY_SIZE>;

/// Changes of single bits of an alarm entry
using AlarmPatch = BytePatch<ALARM_ENTRY_SIZE>;
using AlarmPatches = std::array<AlarmPatch, ALARM_SLOTS>;

/// An empty slot (no alarm stored)
bool alarm_empty(const AlarmEntry &entry);
/// Stores the entries of an alarms packet (11 06 <first slot> <entries>) in the table. Returns false if the frame is
/// no alarms packet, the last slot of the packet otherwise.
bool parse_alarms_frame(const uint8_t *data, size_t len, AlarmTable *table, size_t *last_slot);
/// The entry with the patch applied. An empty slot starts as an alarm which is off, at 00:00, once, without snooze.
AlarmEntry apply_alarm_patch(const AlarmEntry &entry, const AlarmPatch &patch);
/// Whether the entry holds all bits of the patch
bool alarm_matches(const AlarmEntry &entry, const AlarmPatch &patch);
/// 07 05 <slot> <entry>
AlarmFrame build_alarm_frame(uint8_t slot, const AlarmEntry &entry);

/// Parses the live sensor data, notified on 0x0100 while connected: 00 <temperature int16 LE / 100>
/// <humidity uint16 LE / 100>
bool parse_sensor_frame(const uint8_t *data, size_t len, float *temperature, float *humidity);

/// Parses the battery level (0x2A19 of the battery service 0x180F) in percent, false if invalid
bool parse_battery_level(const uint8_t *data, size_t len, uint8_t *level);

/// The name of a ringtone signature: one of the ringtones of the apps, "Custom" for the signatures of an own upload
/// (clOwOck: de ad de ad, be ef be ef) or the signature in hex
void ringtone_name(uint32_t signature, char *name, size_t size);

/// A night window, start inclusive, end exclusive. The same start and end means the whole day.
struct NightWindow {
  uint8_t start_hour;
  uint8_t start_minute;
  uint8_t end_hour;
  uint8_t end_minute;
};
/// The apps turn the night mode off with a window of one minute, the firmware has no on/off switch of its own
static constexpr NightWindow NIGHT_MODE_OFF = {0, 0, 0, 1};

/// The night window of the settings frame
bool config_night_window(const uint8_t *config, size_t len, NightWindow *window);
/// Whether the night window is in use: any window but one of a single minute
bool night_window_enabled(const NightWindow &window);
/// Changes the night window (bytes CONFIG_NIGHT_START to CONFIG_NIGHT_END + 1)
void set_night_window(ConfigPatch *patch, const NightWindow &window);

/// Parses the firmware version frame <length> 0d <ASCII>, e.g. 1.0.1_0130. The first byte counts the bytes which
/// follow it. The version is null-terminated, padding (0x00, 0xFF) is stripped.
bool parse_firmware_frame(const uint8_t *data, size_t len, char *version, size_t version_size);

/// Human readable status of an acknowledgement, "Unknown status 0x03" for a code without a name
using StatusText = std::array<char, 24>;
StatusText status_to_string(uint8_t status);

}  // namespace esphome::qingping_clock
