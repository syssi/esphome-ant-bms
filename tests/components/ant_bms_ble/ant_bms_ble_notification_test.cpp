#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include "ble_traffic.h"
#include "frames_16s_status.h"
#include "frames_20s_status.h"
#include "frames_settings.h"

// Frame assembler tests: the frames arrive as a series of BLE notifications like on the device, instead of being
// handed over in one piece.

namespace esphome::ant_bms_ble::testing {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

static constexpr float V_16S = 52.84f;
static constexpr float V_20S = 84.35f;

// Status frames which differ by their total voltage only
static std::vector<uint8_t> status_16s(uint16_t centivolt) { return with_total_voltage(STATUS_FRAME_16S, centivolt); }

// Register write acknowledgement (function 0x61)
static const std::vector<uint8_t> REGISTER_ACK = {0x7E, 0xA1, 0x61, 0x04, 0x00, 0x02,
                                                  0x01, 0x00, 0xF2, 0x2B, 0xAA, 0x55};

class AntBmsBleNotificationTest : public ::testing::Test {
 protected:
  BleAntBmsBle bms_;
  FrameRecorder rec_{bms_};
};

// -- Test helpers -------------------------------------------------------------

TEST(AntBmsBleNotificationHelperTest, FrameBuilderReproducesCapturedFrames) {
  EXPECT_EQ(with_valid_crc(STATUS_FRAME_16S), STATUS_FRAME_16S);
  EXPECT_EQ(with_valid_crc(STATUS_FRAME_16S_DISCHARGE_OFF), STATUS_FRAME_16S_DISCHARGE_OFF);
  EXPECT_EQ(with_valid_crc(STATUS_FRAME_20S_REMAINING_TIME), STATUS_FRAME_20S_REMAINING_TIME);
  EXPECT_EQ(build_frame(0x12, 0x0000, {0x36, 0x10}), SETTINGS_RESP_CELL_HIGH_PROTECT);
  EXPECT_EQ(build_frame(0x61, 0x0004, {0x01, 0x00}), REGISTER_ACK);

  // The captured device info frames carry 8 more bytes after the CRC of the 32 data bytes
  for (const auto *captured : {&DEVICE_INFO_FRAME, &DEVICE_INFO_FRAME_ISSUE_172}) {
    auto rebuilt = build_frame(0x12, 0x026C, std::vector<uint8_t>(captured->begin() + 6, captured->begin() + 38));
    EXPECT_TRUE(std::equal(rebuilt.begin(), rebuilt.end() - 2, captured->begin()));
  }
}

TEST(AntBmsBleNotificationHelperTest, Split) {
  auto notifications = split(STATUS_FRAME_16S, 20);
  ASSERT_EQ(notifications.size(), 8u);
  EXPECT_EQ(notifications[0].size(), 20u);
  EXPECT_EQ(notifications[7].size(), 12u);
}

// -- Captured frames ----------------------------------------------------------

TEST_F(AntBmsBleNotificationTest, StatusFrame16SInOneNotification) {
  notify(bms_, STATUS_FRAME_16S);
  ASSERT_EQ(rec_.total_voltages.size(), 1u);
  EXPECT_NEAR(rec_.total_voltages[0], V_16S, 0.01f);
  EXPECT_THAT(bms_.frame_buffer_, IsEmpty());
}

TEST_F(AntBmsBleNotificationTest, CapturedStatusFramesAtEveryNotificationSize) {
  for (const auto *frame : {&STATUS_FRAME_16S, &STATUS_FRAME_16S_DISCHARGE_OFF, &STATUS_FRAME_20S_REMAINING_TIME}) {
    for (size_t size = 1; size <= frame->size(); size++) {
      BleAntBmsBle bms;
      FrameRecorder rec(bms);
      send_frame(bms, *frame, size);
      EXPECT_EQ(rec.total_voltages.size(), 1u) << frame->size() << " byte frame, notification size " << size;
      EXPECT_THAT(bms.frame_buffer_, IsEmpty()) << frame->size() << " byte frame, notification size " << size;
    }
  }
}

TEST_F(AntBmsBleNotificationTest, CapturedDeviceInfoFramesAtEveryNotificationSize) {
  for (const auto *frame : {&DEVICE_INFO_FRAME, &DEVICE_INFO_FRAME_ISSUE_172}) {
    for (size_t size = 1; size <= frame->size(); size++) {
      BleAntBmsBle bms;
      FrameRecorder rec(bms);
      send_frame(bms, *frame, size);
      EXPECT_EQ(rec.device_models.size(), 1u) << "notification size " << size;
    }
  }
}

// A frame split into two notifications at any position
TEST_F(AntBmsBleNotificationTest, EverySplitPoint) {
  for (const auto *frame : {&STATUS_FRAME_20S_REMAINING_TIME, &DEVICE_INFO_FRAME_ISSUE_172}) {
    for (size_t at = 1; at < frame->size(); at++) {
      BleAntBmsBle bms;
      FrameRecorder rec(bms);
      notify(bms, std::vector<uint8_t>(frame->begin(), frame->begin() + at));
      EXPECT_FALSE(rec.dispatched()) << "frame parsed before the split at " << at;
      notify(bms, std::vector<uint8_t>(frame->begin() + at, frame->end()));
      EXPECT_TRUE(rec.dispatched()) << "split at " << at;
    }
  }
}

// -- Other frames -------------------------------------------------------------

TEST_F(AntBmsBleNotificationTest, SettingsResponse) {
  notify(bms_, SETTINGS_RESP_CELL_HIGH_PROTECT);
  EXPECT_TRUE(rec_.dispatched());
  EXPECT_THAT(bms_.frame_buffer_, IsEmpty());
}

TEST_F(AntBmsBleNotificationTest, RegisterAcknowledgement) {
  notify(bms_, REGISTER_ACK);
  EXPECT_TRUE(rec_.dispatched());
  EXPECT_THAT(bms_.frame_buffer_, IsEmpty());
}

TEST_F(AntBmsBleNotificationTest, EmptyPayload) {
  notify(bms_, build_frame(0x61, 0x0000, {}));
  EXPECT_TRUE(rec_.dispatched());
}

// Every data length up to the largest frame the assembler accepts (192 bytes, MAX_RESPONSE_SIZE)
TEST_F(AntBmsBleNotificationTest, EveryDataLength) {
  for (size_t len = 0; len <= 182; len++) {
    std::vector<uint8_t> data(len);
    for (size_t i = 0; i < len; i++)
      data[i] = uint8_t(i * 7 + len);
    for (size_t size : NOTIFICATION_SIZES) {
      send_frame(bms_, build_frame(0x61, 0x0000, data), size);
      EXPECT_TRUE(rec_.dispatched()) << "data length " << len << ", notification size " << size;
      EXPECT_THAT(bms_.frame_buffer_, IsEmpty()) << "data length " << len << ", notification size " << size;
    }
  }
}

// -- Consecutive frames -------------------------------------------------------

TEST_F(AntBmsBleNotificationTest, FrameSequence) {
  for (size_t size : NOTIFICATION_SIZES) {
    BleAntBmsBle bms;
    FrameRecorder rec(bms);
    send_frame(bms, status_16s(5001), size);
    send_frame(bms, DEVICE_INFO_FRAME, size);
    send_frame(bms, SETTINGS_RESP_CELL_HIGH_PROTECT, size);
    send_frame(bms, REGISTER_ACK, size);
    send_frame(bms, STATUS_FRAME_20S_REMAINING_TIME, size);
    send_frame(bms, DEVICE_INFO_FRAME_ISSUE_172, size);
    send_frame(bms, status_16s(5002), size);

    ASSERT_EQ(rec.total_voltages.size(), 3u) << "notification size " << size;
    EXPECT_NEAR(rec.total_voltages[0], 50.01f, 0.001f);
    EXPECT_NEAR(rec.total_voltages[1], V_20S, 0.01f);
    EXPECT_NEAR(rec.total_voltages[2], 50.02f, 0.001f);
    EXPECT_THAT(rec.device_models, ElementsAre("16ZM", "22PHB8TB130A"));
  }
}

// -- Corrupted and lost data --------------------------------------------------

TEST_F(AntBmsBleNotificationTest, CrcErrorDropsFrame) {
  auto frame = STATUS_FRAME_16S;
  frame[frame.size() - 4] ^= 0x01;
  send_frame(bms_, frame, 20);
  EXPECT_FALSE(rec_.dispatched());
  EXPECT_THAT(bms_.frame_buffer_, IsEmpty());

  send_frame(bms_, status_16s(5002), 20);
  ASSERT_EQ(rec_.total_voltages.size(), 1u);
  EXPECT_NEAR(rec_.total_voltages[0], 50.02f, 0.001f);
}

// A single flipped bit anywhere from the second byte (the first byte isn't covered by the CRC) to the end of
// frame must never let a frame through. The next frame has to be parsed again.
TEST_F(AntBmsBleNotificationTest, BitErrorAnywhereIsRejected) {
  const auto good = status_16s(5001);
  for (size_t pos = 1; pos < good.size(); pos++) {
    for (uint8_t mask : {0x01, 0x80}) {
      BleAntBmsBle bms;
      FrameRecorder rec(bms);
      auto bad = good;
      bad[pos] ^= mask;
      send_frame(bms, bad, 20);
      EXPECT_FALSE(rec.dispatched()) << "byte " << pos << " mask " << int(mask);
      send_frame(bms, status_16s(5002), 20);
      ASSERT_EQ(rec.total_voltages.size(), 1u) << "byte " << pos << " mask " << int(mask);
      EXPECT_NEAR(rec.total_voltages[0], 50.02f, 0.001f);
    }
  }
}

// One notification of a frame gets lost. The incomplete frame must be dropped, the next frame parsed.
TEST_F(AntBmsBleNotificationTest, LostNotification) {
  for (size_t size : NOTIFICATION_SIZES) {
    auto notifications = split(STATUS_FRAME_20S_REMAINING_TIME, size);
    for (size_t lost = 0; lost < notifications.size(); lost++) {
      BleAntBmsBle bms;
      FrameRecorder rec(bms);
      auto incomplete = notifications;
      incomplete.erase(incomplete.begin() + lost);
      notify_all(bms, incomplete);
      EXPECT_FALSE(rec.dispatched()) << "notification size " << size << ", lost " << lost;
      send_frame(bms, status_16s(5002), size);
      ASSERT_EQ(rec.total_voltages.size(), 1u) << "notification size " << size << ", lost " << lost;
      EXPECT_NEAR(rec.total_voltages[0], 50.02f, 0.001f);
    }
  }
}

// A notification carries more bytes after the end of frame. The buffer doesn't match the frame length, the frame
// is dropped and the buffer is cleared. (Frames of function 0x12 are exempt from the length check, see the device
// info frames.)
TEST_F(AntBmsBleNotificationTest, TrailingBytesAfterFrame) {
  auto notifications = split(REGISTER_ACK, 20);
  notifications.back().insert(notifications.back().end(), {0x00, 0xAA, 0x55});
  notify_all(bms_, notifications);
  EXPECT_FALSE(rec_.dispatched());
  EXPECT_THAT(bms_.frame_buffer_, IsEmpty());

  send_frame(bms_, STATUS_FRAME_16S, 20);
  EXPECT_EQ(rec_.total_voltages.size(), 1u);
}

// Notifications that don't belong to a frame (noise, foreign data) before a frame
TEST_F(AntBmsBleNotificationTest, NoiseBeforeFrame) {
  const std::vector<std::vector<uint8_t>> noises = {
      {0x00},
      {0xFF, 0xFF, 0xFF},
      {0x7E},
      {0x7E, 0xA1},
      {0x7E, 0xA1, 0x11, 0x00, 0x00, 0x8E},
      {0xAA, 0x55},
      std::vector<uint8_t>(20, 0x55),
  };
  for (const auto &noise : noises) {
    BleAntBmsBle bms;
    FrameRecorder rec(bms);
    notify(bms, noise);
    send_frame(bms, STATUS_FRAME_16S, 20);
    EXPECT_EQ(rec.total_voltages.size(), 1u) << "noise of " << noise.size() << " bytes";
  }
}

// Data without a frame start fills the buffer. It must not grow without bounds and must not block the next frame.
TEST_F(AntBmsBleNotificationTest, BufferLimit) {
  for (int i = 0; i < 100; i++)
    notify(bms_, std::vector<uint8_t>(20, 0x11));
  EXPECT_LE(bms_.frame_buffer_.size(), 256u);
  EXPECT_FALSE(rec_.dispatched());

  send_frame(bms_, STATUS_FRAME_16S, 20);
  EXPECT_EQ(rec_.total_voltages.size(), 1u);
}

TEST_F(AntBmsBleNotificationTest, ZeroLengthNotificationsInBetween) {
  auto notifications = split(STATUS_FRAME_16S, 20);
  for (const auto &notification : notifications) {
    bms_.assemble(nullptr, 0);
    notify(bms_, notification);
    bms_.assemble(notification.data(), 0);
  }
  EXPECT_EQ(rec_.total_voltages.size(), 1u);
}

// -- Known limitations --------------------------------------------------------

// The assembler takes a buffer ending with 0xAA 0x55 for a complete frame. A notification ending with these two
// bytes inside the payload drops the frame (it fails the length check). Enable once the assembler determines the
// end of frame from the data length.
TEST_F(AntBmsBleNotificationTest, DISABLED_EndSequenceInsidePayloadAtNotificationBoundary) {
  std::vector<uint8_t> data(30, 0x00);
  data[12] = 0xAA;
  data[13] = 0x55;
  auto frame = build_frame(0x61, 0x0000, data);
  ASSERT_EQ(frame[19], 0x55);
  send_frame(bms_, frame, 20);
  EXPECT_TRUE(rec_.dispatched());
}

// The assembler resets its buffer on every notification starting with 0x7E 0xA1. A notification starting with these
// two bytes inside the payload drops the frame. Enable once the assembler determines the end of frame from the data
// length.
TEST_F(AntBmsBleNotificationTest, DISABLED_StartSequenceInsidePayloadAtNotificationBoundary) {
  // The second notification starts with 0x7E 0xA1
  std::vector<uint8_t> data(30, 0x00);
  data[14] = 0x7E;
  data[15] = 0xA1;
  auto frame = build_frame(0x61, 0x0000, data);
  ASSERT_EQ(frame[20], 0x7E);
  send_frame(bms_, frame, 20);
  EXPECT_TRUE(rec_.dispatched());
}

}  // namespace esphome::ant_bms_ble::testing
