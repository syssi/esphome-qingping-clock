#include "esphome/components/qingping_clock/qingping_protocol.h"

#include <gtest/gtest.h>

#include <vector>

namespace esphome::qingping_clock::testing {

// Frames captured from a CGD1 (firmware of December 2026)
static const std::vector<uint8_t> CONFIG_UTC_PLUS_1{0x13, 0x02, 0x01, 0x58, 0x02, 0x01, 0x0a, 0x0a, 0x1a, 0x00,
                                                    0x00, 0x00, 0x01, 0x01, 0x00, 0xff, 0x6e, 0x70, 0xb6, 0x59};
static const std::vector<uint8_t> CONFIG_UTC_PLUS_2{0x13, 0x02, 0x01, 0x58, 0x02, 0x01, 0x14, 0x0a, 0x1a, 0x00,
                                                    0x00, 0x00, 0x01, 0x01, 0x00, 0xff, 0x6e, 0x70, 0xb6, 0x59};
static constexpr Token TOKEN = {0xea, 0x60, 0x0e, 0x96, 0x42, 0x87, 0xea, 0x7d,
                                0x17, 0x89, 0x49, 0x00, 0xda, 0x61, 0x74, 0xbd};

TEST(QingpingClockAuth, BuildsTheAuthInitFrame) {
  EXPECT_EQ(build_auth_frame(CMD_AUTH_INIT, TOKEN), (AuthFrame{0x11, 0x01, 0xea, 0x60, 0x0e, 0x96, 0x42, 0x87, 0xea,
                                                               0x7d, 0x17, 0x89, 0x49, 0x00, 0xda, 0x61, 0x74, 0xbd}));
}

TEST(QingpingClockAuth, BuildsTheAuthConfirmFrame) {
  const auto frame = build_auth_frame(CMD_AUTH_CONFIRM, TOKEN);
  EXPECT_EQ(frame[0], 0x11);
  EXPECT_EQ(frame[1], 0x02);
  EXPECT_EQ(frame[17], 0xbd);
}

TEST(QingpingClockAuth, RecognizesTheFramesWithTheToken) {
  for (const uint8_t cmd : {CMD_AUTH_INIT, CMD_AUTH_CONFIRM}) {
    const auto frame = build_auth_frame(cmd, TOKEN);
    EXPECT_TRUE(is_auth_frame(frame.data(), frame.size()));
  }
  const auto time = build_time_frame(1797159600);
  EXPECT_FALSE(is_auth_frame(time.data(), time.size()));
  EXPECT_FALSE(is_auth_frame(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size()));
}

TEST(QingpingClockTime, EncodesTheTimestampLittleEndian) {
  // 2026-12-13 11:00:00 UTC, displayed as 12:00 with a UTC offset of +60 minutes
  EXPECT_EQ(build_time_frame(1797159600), (TimeFrame{0x05, 0x09, 0xb0, 0x7a, 0x1e, 0x6b}));
}

TEST(QingpingClockAck, ParsesTheAcknowledgements) {
  uint8_t cmd = 0, status = 0xFF;
  const std::vector<uint8_t> time_ok{0x04, 0xff, 0x09, 0x00, 0x00};
  ASSERT_TRUE(parse_ack(time_ok.data(), time_ok.size(), &cmd, &status));
  EXPECT_EQ(cmd, CMD_SET_TIME);
  EXPECT_EQ(status, STATUS_OK);

  // Auth init outside of the pairing mode
  const std::vector<uint8_t> pairing_mode_required{0x04, 0xff, 0x01, 0x00, 0x06};
  ASSERT_TRUE(parse_ack(pairing_mode_required.data(), pairing_mode_required.size(), &cmd, &status));
  EXPECT_EQ(cmd, CMD_AUTH_INIT);
  EXPECT_EQ(status, STATUS_PAIRING_MODE_REQUIRED);

  // Auth confirm without a stored token
  const std::vector<uint8_t> not_paired{0x04, 0xff, 0x02, 0x00, 0x08};
  ASSERT_TRUE(parse_ack(not_paired.data(), not_paired.size(), &cmd, &status));
  EXPECT_EQ(cmd, CMD_AUTH_CONFIRM);
  EXPECT_EQ(status, STATUS_NOT_PAIRED);
}

TEST(QingpingClockAck, RejectsOtherFrames) {
  uint8_t cmd = 0, status = 0;
  const std::vector<uint8_t> too_short{0x04, 0xff, 0x09, 0x00};
  EXPECT_FALSE(parse_ack(too_short.data(), too_short.size(), &cmd, &status));
  EXPECT_FALSE(parse_ack(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size(), &cmd, &status));
}

TEST(QingpingClockConfig, RecognizesTheConfigFrame) {
  EXPECT_TRUE(is_config_frame(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size()));
  const std::vector<uint8_t> ack{0x04, 0xff, 0x01, 0x00, 0x00};
  EXPECT_FALSE(is_config_frame(ack.data(), ack.size()));
  EXPECT_FALSE(is_config_frame(CONFIG_UTC_PLUS_1.data(), CONFIG_MIN_SIZE - 1));
}

TEST(QingpingClockConfig, ReadsTheTimezoneOffset) {
  EXPECT_EQ(config_timezone_offset(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size()), 60);
  EXPECT_EQ(config_timezone_offset(CONFIG_UTC_PLUS_2.data(), CONFIG_UTC_PLUS_2.size()), 120);

  auto west = CONFIG_UTC_PLUS_1;
  west[CONFIG_TIMEZONE_MAGNITUDE] = 50;
  west[CONFIG_TIMEZONE_SIGN] = 0;
  EXPECT_EQ(config_timezone_offset(west.data(), west.size()), -300);
}

static ConfigPatch timezone_patch(int32_t offset_minutes) {
  ConfigPatch patch;
  set_timezone(&patch, offset_minutes);
  return patch;
}

TEST(QingpingClockConfig, ComparesTheTimezoneOffset) {
  EXPECT_TRUE(config_matches(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size(), timezone_patch(60)));
  EXPECT_FALSE(config_matches(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size(), timezone_patch(120)));
  EXPECT_FALSE(config_matches(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size(), timezone_patch(-60)));
  EXPECT_TRUE(config_matches(CONFIG_UTC_PLUS_2.data(), CONFIG_UTC_PLUS_2.size(), timezone_patch(120)));
}

TEST(QingpingClockConfig, BuildsTheFrameWrittenForSummerTime) {
  // Alarm duration (58 02: 600 s) and ringtone (6e 70 b6 59: Lively Piano) are kept
  EXPECT_EQ(build_config_frame(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size(), timezone_patch(120)),
            (ConfigFrame{0x13, 0x01, 0x01, 0x58, 0x02, 0x01, 0x14, 0x0a, 0x1a, 0x00,
                         0x00, 0x00, 0x01, 0x01, 0x00, 0xff, 0x6e, 0x70, 0xb6, 0x59}));
}

TEST(QingpingClockConfig, BuildsTheFrameWrittenForWinterTime) {
  EXPECT_EQ(build_config_frame(CONFIG_UTC_PLUS_2.data(), CONFIG_UTC_PLUS_2.size(), timezone_patch(60)),
            (ConfigFrame{0x13, 0x01, 0x01, 0x58, 0x02, 0x01, 0x0a, 0x0a, 0x1a, 0x00,
                         0x00, 0x00, 0x01, 0x01, 0x00, 0xff, 0x6e, 0x70, 0xb6, 0x59}));
}

TEST(QingpingClockConfig, EncodesNegativeOffsetsWithTheSignByte) {
  const auto frame = build_config_frame(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size(), timezone_patch(-300));
  EXPECT_EQ(frame[CONFIG_TIMEZONE_MAGNITUDE], 50);
  EXPECT_EQ(frame[CONFIG_TIMEZONE_SIGN], 0);
}

TEST(QingpingClockConfig, PadsAShortConfigFrame) {
  const auto frame = build_config_frame(CONFIG_UTC_PLUS_1.data(), CONFIG_MIN_SIZE, timezone_patch(60));
  EXPECT_EQ(frame[14], 0x00);
  for (size_t i = 15; i < CONFIG_SIZE; i++)
    EXPECT_EQ(frame[i], 0xff);
}

TEST(QingpingClockConfig, ReadsTheDisplayFlags) {
  // English, 24 hours, Celsius
  EXPECT_EQ(CONFIG_UTC_PLUS_1[CONFIG_FLAGS] & FLAG_ENGLISH, FLAG_ENGLISH);
  EXPECT_EQ(CONFIG_UTC_PLUS_1[CONFIG_FLAGS] & FLAG_12H, 0);
  EXPECT_EQ(CONFIG_UTC_PLUS_1[CONFIG_FLAGS] & FLAG_FAHRENHEIT, 0);
}

TEST(QingpingClockConfig, ChangesSingleFlagsOnly) {
  auto config = CONFIG_UTC_PLUS_1;
  config[CONFIG_FLAGS] = 0x11;  // English, alarms off
  ConfigPatch patch;
  patch.set(CONFIG_FLAGS, FLAG_12H, FLAG_12H);
  patch.set(CONFIG_FLAGS, FLAG_FAHRENHEIT, FLAG_FAHRENHEIT);
  patch.set(CONFIG_FLAGS, FLAG_ENGLISH, 0);
  EXPECT_FALSE(config_matches(config.data(), config.size(), patch));

  const auto frame = build_config_frame(config.data(), config.size(), patch);
  EXPECT_EQ(frame[CONFIG_FLAGS], 0x16);
  EXPECT_EQ(frame[CONFIG_TIMEZONE_MAGNITUDE], 0x0a);

  auto written = frame;
  written[1] = 0x02;  // read back
  EXPECT_TRUE(config_matches(written.data(), written.size(), patch));
}

TEST(QingpingClockConfig, OverridesAnEarlierChangeOfTheSameBit) {
  ConfigPatch patch;
  patch.set(CONFIG_FLAGS, FLAG_12H, FLAG_12H);
  patch.set(CONFIG_FLAGS, FLAG_12H, 0);
  EXPECT_EQ(patch.mask[CONFIG_FLAGS], FLAG_12H);
  EXPECT_EQ(patch.value[CONFIG_FLAGS], 0);
}

TEST(QingpingClockConfig, NeverPatchesTheHeader) {
  ConfigPatch patch;
  EXPECT_TRUE(patch.empty());
  patch.set(0, 0xFF, 0x00);
  patch.set(1, 0xFF, 0x00);
  patch.set(CONFIG_SIZE, 0xFF, 0x00);
  EXPECT_TRUE(patch.empty());
}

TEST(QingpingClockConfig, MergesAFailedWriteUnderNewerChanges) {
  ConfigPatch failed;
  failed.set(CONFIG_FLAGS, FLAG_12H | FLAG_FAHRENHEIT, FLAG_12H | FLAG_FAHRENHEIT);
  ConfigPatch newer;
  newer.set(CONFIG_FLAGS, FLAG_12H, 0);
  newer.merge_under(failed);
  EXPECT_EQ(newer.mask[CONFIG_FLAGS], FLAG_12H | FLAG_FAHRENHEIT);
  EXPECT_EQ(newer.value[CONFIG_FLAGS], FLAG_FAHRENHEIT);
}

TEST(QingpingClockConfig, ChangesOneBrightnessNibbleOnly) {
  // Captured: 1a, day 10 %, night 100 %
  ConfigPatch patch;
  patch.set(CONFIG_BRIGHTNESS, 0xF0, 8 << 4);  // day 80 %
  auto frame = build_config_frame(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size(), patch);
  EXPECT_EQ(frame[CONFIG_BRIGHTNESS], 0x8a);

  patch.set(CONFIG_BRIGHTNESS, 0x0F, 3);  // night 30 %
  frame = build_config_frame(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size(), patch);
  EXPECT_EQ(frame[CONFIG_BRIGHTNESS], 0x83);
  EXPECT_EQ(frame[CONFIG_BACKLIGHT], 0x0a);
}

TEST(QingpingClockConfig, ChangesTheBacklightDuration) {
  ConfigPatch patch;
  patch.set(CONFIG_BACKLIGHT, 0xFF, 30);
  const auto frame = build_config_frame(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size(), patch);
  EXPECT_EQ(frame[CONFIG_BACKLIGHT], 30);
  EXPECT_EQ(frame[CONFIG_BRIGHTNESS], 0x1a);
}

TEST(QingpingClockNightMode, ReadsTheCapturedWindowAsOff) {
  // Captured: 00:00-00:01, written by the app with the night mode off
  NightWindow window{};
  ASSERT_TRUE(config_night_window(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size(), &window));
  EXPECT_EQ(window.start_hour, 0);
  EXPECT_EQ(window.start_minute, 0);
  EXPECT_EQ(window.end_hour, 0);
  EXPECT_EQ(window.end_minute, 1);
  EXPECT_FALSE(night_window_enabled(window));
}

TEST(QingpingClockNightMode, TreatsOnlyOneMinuteWindowsAsOff) {
  EXPECT_FALSE(night_window_enabled({21, 0, 21, 1}));  // Qingping+
  EXPECT_FALSE(night_window_enabled({23, 59, 0, 0}));  // across midnight
  EXPECT_TRUE(night_window_enabled({22, 0, 7, 0}));
  EXPECT_TRUE(night_window_enabled({7, 0, 7, 0}));  // the whole day
  EXPECT_TRUE(night_window_enabled({0, 1, 0, 0}));  // all but one minute
}

TEST(QingpingClockNightMode, WritesTheWindowOnly) {
  ConfigPatch patch;
  set_night_window(&patch, {22, 30, 6, 45});
  const auto frame = build_config_frame(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size(), patch);
  EXPECT_EQ(frame, (ConfigFrame{0x13, 0x01, 0x01, 0x58, 0x02, 0x01, 0x0a, 0x0a, 0x1a, 22,
                                30,   6,    45,   0x01, 0x00, 0xff, 0x6e, 0x70, 0xb6, 0x59}));

  set_night_window(&patch, NIGHT_MODE_OFF);
  EXPECT_TRUE(config_matches(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size(), patch));
}

TEST(QingpingClockSound, ReadsTheCapturedSoundSettings) {
  uint32_t value = 0;
  ASSERT_TRUE(config_field(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size(), CONFIG_VOLUME, 1, true, &value));
  EXPECT_EQ(value, 1u);
  // 58 02: 600 s
  ASSERT_TRUE(config_field(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size(), CONFIG_ALARM_DURATION, 2, true, &value));
  EXPECT_EQ(value, 600u);
  // Lively Piano
  ASSERT_TRUE(config_field(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size(), CONFIG_RINGTONE, 4, false, &value));
  EXPECT_EQ(value, 0x6E70B659u);
}

TEST(QingpingClockSound, RejectsFieldsBeyondTheFrame) {
  uint32_t value = 0;
  EXPECT_FALSE(config_field(CONFIG_UTC_PLUS_1.data(), CONFIG_MIN_SIZE, CONFIG_RINGTONE, 4, false, &value));
  EXPECT_FALSE(config_field(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size(), CONFIG_RINGTONE, 5, false, &value));
}

TEST(QingpingClockSound, WritesTheSoundSettings) {
  ConfigPatch patch;
  set_config_field(&patch, CONFIG_VOLUME, 1, true, 4);
  set_config_field(&patch, CONFIG_ALARM_DURATION, 2, true, 5999);   // 6f 17
  set_config_field(&patch, CONFIG_RINGTONE, 4, false, 0xEA2D4C02);  // Cuckoo
  const auto frame = build_config_frame(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size(), patch);
  EXPECT_EQ(frame, (ConfigFrame{0x13, 0x01, 0x04, 0x6f, 0x17, 0x01, 0x0a, 0x0a, 0x1a, 0x00,
                                0x00, 0x00, 0x01, 0x01, 0x00, 0xff, 0xea, 0x2d, 0x4c, 0x02}));
}

TEST(QingpingClockSound, NamesTheRingtone) {
  char name[24];
  ringtone_name(0x6E70B659, name, sizeof(name));
  EXPECT_STREQ(name, "Lively Piano");
  ringtone_name(0xDEADDEAD, name, sizeof(name));
  EXPECT_STREQ(name, "Custom");
  ringtone_name(0x12345678, name, sizeof(name));
  EXPECT_STREQ(name, "12345678");
}

TEST(QingpingClockSound, BuildsTheTestToneFrame) {
  EXPECT_EQ(build_test_tone_frame(3), (TestToneFrame{0x02, 0x04, 0x03}));
}

TEST(QingpingClockBrightness, BuildsTheBrightnessPreviewFrame) {
  // 02 03 <level>, the level is the brightness in 10 % steps (0-10)
  EXPECT_EQ(build_brightness_preview_frame(0), (BrightnessPreviewFrame{0x02, 0x03, 0x00}));
  EXPECT_EQ(build_brightness_preview_frame(1), (BrightnessPreviewFrame{0x02, 0x03, 0x01}));
  EXPECT_EQ(build_brightness_preview_frame(10), (BrightnessPreviewFrame{0x02, 0x03, 0x0A}));
}

// Captured: the first and the last of the 6 packets answering 01 06, alarm 0 set to Sunday 20:09 and off
static const std::vector<uint8_t> ALARMS_FIRST{0x11, 0x06, 0x00, 0x00, 0x14, 0x09, 0x40, 0x00, 0xff,
                                               0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
static const std::vector<uint8_t> ALARMS_LAST{0x11, 0x06, 0x0f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
                                              0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};

TEST(QingpingClockAlarms, ParsesTheCapturedPackets) {
  AlarmTable table{};
  size_t last = 0;
  ASSERT_TRUE(parse_alarms_frame(ALARMS_FIRST.data(), ALARMS_FIRST.size(), &table, &last));
  EXPECT_EQ(last, 2u);
  EXPECT_FALSE(alarm_empty(table[0]));
  EXPECT_EQ(table[0], (AlarmEntry{0x00, 20, 9, 0x40, 0x00}));
  EXPECT_TRUE(alarm_empty(table[1]));

  // The last packet starts at slot 15, the entries beyond slot 15 are ignored
  ASSERT_TRUE(parse_alarms_frame(ALARMS_LAST.data(), ALARMS_LAST.size(), &table, &last));
  EXPECT_EQ(last, 15u);
  EXPECT_TRUE(alarm_empty(table[15]));
}

TEST(QingpingClockAlarms, IgnoresOtherFrames) {
  AlarmTable table{};
  size_t last = 0;
  EXPECT_FALSE(parse_alarms_frame(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size(), &table, &last));
  const std::vector<uint8_t> ack{0x04, 0xff, 0x05, 0x00, 0x00};
  EXPECT_FALSE(parse_alarms_frame(ack.data(), ack.size(), &table, &last));
}

TEST(QingpingClockAlarms, BuildsTheCapturedAlarmFrames) {
  // An empty slot starts as an alarm which is off, at 00:00, once
  const AlarmEntry empty{0xff, 0xff, 0xff, 0xff, 0xff};
  AlarmPatch patch;
  patch.set(ALARM_HOUR, 0xFF, 20);
  patch.set(ALARM_MINUTE, 0xFF, 9);
  EXPECT_EQ(build_alarm_frame(0, apply_alarm_patch(empty, patch)),
            (AlarmFrame{0x07, 0x05, 0x00, 0x00, 0x14, 0x09, 0x00, 0x00}));

  // Sunday, then on
  const AlarmEntry once{0x00, 20, 9, 0x00, 0x00};
  AlarmPatch sunday;
  sunday.set(ALARM_DAYS, 0x40, 0x40);
  EXPECT_EQ(build_alarm_frame(0, apply_alarm_patch(once, sunday)),
            (AlarmFrame{0x07, 0x05, 0x00, 0x00, 0x14, 0x09, 0x40, 0x00}));
  AlarmPatch on;
  on.set(ALARM_ENABLED, 0xFF, 1);
  EXPECT_EQ(build_alarm_frame(0, apply_alarm_patch({0x00, 20, 9, 0x40, 0x00}, on)),
            (AlarmFrame{0x07, 0x05, 0x00, 0x01, 0x14, 0x09, 0x40, 0x00}));
}

TEST(QingpingClockAlarms, ComparesTheWrittenChanges) {
  AlarmPatch patch;
  patch.set(ALARM_DAYS, 0x40, 0x40);
  EXPECT_TRUE(alarm_matches({0x01, 20, 9, 0x41, 0x00}, patch));
  EXPECT_FALSE(alarm_matches({0x01, 20, 9, 0x01, 0x00}, patch));
  // An empty slot holds no changes
  EXPECT_FALSE(alarm_matches({0xff, 0xff, 0xff, 0xff, 0xff}, patch));
  EXPECT_TRUE(alarm_matches({0xff, 0xff, 0xff, 0xff, 0xff}, AlarmPatch{}));
}

TEST(QingpingClockAlarms, ChangesTheAlarmsOffFlagOnly) {
  ConfigPatch patch;
  patch.set(CONFIG_FLAGS, FLAG_ALARMS_OFF, FLAG_ALARMS_OFF);
  const auto frame = build_config_frame(CONFIG_UTC_PLUS_1.data(), CONFIG_UTC_PLUS_1.size(), patch);
  EXPECT_EQ(frame[CONFIG_FLAGS], 0x11);
}

TEST(QingpingClockSensors, ParsesTheCapturedSensorData) {
  // Captured on 0x0100 about one second after the authentication
  const std::vector<uint8_t> frame{0x00, 0x20, 0x08, 0xd4, 0x17};
  float temperature = 0;
  float humidity = 0;
  ASSERT_TRUE(parse_sensor_frame(frame.data(), frame.size(), &temperature, &humidity));
  EXPECT_FLOAT_EQ(temperature, 20.80f);
  EXPECT_FLOAT_EQ(humidity, 61.00f);
}

TEST(QingpingClockSensors, ParsesNegativeTemperatures) {
  const std::vector<uint8_t> frame{0x00, 0x0c, 0xfe, 0x10, 0x27};  // -5.00 °C, 100.00 %
  float temperature = 0;
  float humidity = 0;
  ASSERT_TRUE(parse_sensor_frame(frame.data(), frame.size(), &temperature, &humidity));
  EXPECT_FLOAT_EQ(temperature, -5.00f);
  EXPECT_FLOAT_EQ(humidity, 100.00f);
}

TEST(QingpingClockSensors, RejectsOtherFrames) {
  float temperature = 0;
  float humidity = 0;
  const std::vector<uint8_t> ack{0x04, 0xff, 0x05, 0x00, 0x00};
  EXPECT_FALSE(parse_sensor_frame(ack.data(), ack.size(), &temperature, &humidity));
  const std::vector<uint8_t> short_frame{0x00, 0x20, 0x08};
  EXPECT_FALSE(parse_sensor_frame(short_frame.data(), short_frame.size(), &temperature, &humidity));
}

TEST(QingpingClockSensors, ParsesTheBatteryLevel) {
  // Read from 0x2A19 (handle 0x0011) of the test clock
  const std::vector<uint8_t> captured{99};
  uint8_t level = 0;
  ASSERT_TRUE(parse_battery_level(captured.data(), captured.size(), &level));
  EXPECT_EQ(level, 99);
  const std::vector<uint8_t> invalid{101};
  EXPECT_FALSE(parse_battery_level(invalid.data(), invalid.size(), &level));
  EXPECT_FALSE(parse_battery_level(captured.data(), 0, &level));
}

TEST(QingpingClockFirmware, ParsesTheCapturedVersion) {
  const std::vector<uint8_t> frame{0x0b, 0x0d, 0x31, 0x2e, 0x30, 0x2e, 0x31, 0x5f, 0x30, 0x31, 0x33, 0x30};
  char version[FIRMWARE_VERSION_SIZE];
  ASSERT_TRUE(parse_firmware_frame(frame.data(), frame.size(), version, sizeof(version)));
  EXPECT_STREQ(version, "1.0.1_0130");
}

TEST(QingpingClockFirmware, StripsThePadding) {
  const std::vector<uint8_t> frame{0x0b, 0x0d, 0x31, 0x2e, 0x30, 0x2e, 0x31, 0x00, 0xff, 0xff, 0xff, 0xff};
  char version[FIRMWARE_VERSION_SIZE];
  ASSERT_TRUE(parse_firmware_frame(frame.data(), frame.size(), version, sizeof(version)));
  EXPECT_STREQ(version, "1.0.1");
}

TEST(QingpingClockFirmware, TruncatesToTheBuffer) {
  const std::vector<uint8_t> frame{0x0b, 0x0d, 0x31, 0x2e, 0x30, 0x2e, 0x31, 0x5f, 0x30, 0x31, 0x33, 0x30};
  char version[6];
  ASSERT_TRUE(parse_firmware_frame(frame.data(), frame.size(), version, sizeof(version)));
  EXPECT_STREQ(version, "1.0.1");
}

TEST(QingpingClockFirmware, RejectsOtherFrames) {
  char version[FIRMWARE_VERSION_SIZE];
  const std::vector<uint8_t> ack{0x04, 0xff, 0x09, 0x00, 0x00};
  EXPECT_FALSE(parse_firmware_frame(ack.data(), ack.size(), version, sizeof(version)));
  // The length byte announces more bytes than received
  const std::vector<uint8_t> truncated{0x0b, 0x0d, 0x31, 0x2e, 0x30};
  EXPECT_FALSE(parse_firmware_frame(truncated.data(), truncated.size(), version, sizeof(version)));
  const std::vector<uint8_t> binary{0x03, 0x0d, 0x01, 0x02};
  EXPECT_FALSE(parse_firmware_frame(binary.data(), binary.size(), version, sizeof(version)));
}

TEST(QingpingClockStatus, NamesTheStatusCodes) {
  EXPECT_STREQ(status_to_string(STATUS_OK).data(), "OK");
  EXPECT_STREQ(status_to_string(0x02).data(), "Unknown command");
  EXPECT_STREQ(status_to_string(0x07).data(), "Invalid state");
  EXPECT_STREQ(status_to_string(STATUS_PAIRING_MODE_REQUIRED).data(), "Pairing mode required");
  EXPECT_STREQ(status_to_string(STATUS_NOT_PAIRED).data(), "Not paired");
  EXPECT_STREQ(status_to_string(0x03).data(), "Unknown status 0x03");
  EXPECT_STREQ(status_to_string(0xFF).data(), "Unknown status 0xFF");
}

}  // namespace esphome::qingping_clock::testing
