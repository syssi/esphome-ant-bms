#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <cmath>
#include "frames_16s_status.h"
#include "frames_20s_status.h"
#include "frames_settings.h"
#include "uart_traffic.h"

// Frame parser tests: the bytes travel through the UART (MockUART -> loop() -> parse_ant_bms_byte_()) like on the
// device, instead of being handed to the frame handlers directly.

namespace esphome::ant_bms::testing {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

static constexpr float V_16S = 52.84f;
static constexpr float V_20S = 84.35f;

// Status frames which differ by their total voltage only
static std::vector<uint8_t> status_16s(uint16_t centivolt) { return with_total_voltage(STATUS_FRAME_16S, centivolt); }

// Register write acknowledgement (function 0x61), see the protocol notes in ant_bms.cpp
static const std::vector<uint8_t> REGISTER_ACK = {0x7E, 0xA1, 0x61, 0x04, 0x00, 0x02,
                                                  0x01, 0x00, 0xF2, 0x2B, 0xAA, 0x55};

class AntBmsUartTest : public ::testing::Test {
 protected:
  UartAntBms bms_;
  FrameRecorder rec_{bms_};
};

// -- Test helpers -------------------------------------------------------------

TEST(AntBmsUartHelperTest, FrameBuilderReproducesCapturedFrames) {
  EXPECT_EQ(with_valid_crc(STATUS_FRAME_16S), STATUS_FRAME_16S);
  EXPECT_EQ(with_valid_crc(STATUS_FRAME_16S_DISCHARGE_OFF), STATUS_FRAME_16S_DISCHARGE_OFF);
  EXPECT_EQ(with_valid_crc(STATUS_FRAME_20S_REMAINING_TIME), STATUS_FRAME_20S_REMAINING_TIME);
  EXPECT_EQ(build_frame(0x12, 0x0000, {0x36, 0x10}), SETTINGS_RESP_CELL_HIGH_PROTECT);
  EXPECT_EQ(build_frame(0x61, 0x0004, {0x01, 0x00}), REGISTER_ACK);

  // Captured frames with extra section: FF 0B 00 00 (no extra data) and the extra CRC
  EXPECT_EQ(with_extra_section(
                build_frame(0x12, 0x026C,
                            std::vector<uint8_t>(DEVICE_INFO_FRAME.begin() + 6, DEVICE_INFO_FRAME.begin() + 38)),
                0x0B, {}),
            DEVICE_INFO_FRAME);
  EXPECT_EQ(with_extra_section(build_frame(0x12, 0x0000,
                                           std::vector<uint8_t>(SETTINGS_RESP_BLOCK_WITH_EXTRA_SECTION.begin() + 6,
                                                                SETTINGS_RESP_BLOCK_WITH_EXTRA_SECTION.begin() + 62)),
                               0x0B, {}),
            SETTINGS_RESP_BLOCK_WITH_EXTRA_SECTION);
}

TEST(AntBmsUartHelperTest, TotalVoltageMarker) {
  UartAntBms bms;
  FrameRecorder rec(bms);
  bms.on_ant_bms_data(status_16s(5000));
  bms.on_ant_bms_data(with_total_voltage(STATUS_FRAME_20S_REMAINING_TIME, 7000));
  ASSERT_EQ(rec.total_voltages.size(), 2u);
  EXPECT_NEAR(rec.total_voltages[0], 50.00f, 0.001f);
  EXPECT_NEAR(rec.total_voltages[1], 70.00f, 0.001f);
}

// -- Single frames ------------------------------------------------------------

TEST_F(AntBmsUartTest, StatusFrame16S) {
  receive(bms_, STATUS_FRAME_16S);
  ASSERT_EQ(rec_.total_voltages.size(), 1u);
  EXPECT_NEAR(rec_.total_voltages[0], V_16S, 0.01f);
  EXPECT_THAT(bms_.rx_buffer_, IsEmpty());
}

TEST_F(AntBmsUartTest, StatusFrame16SDischargeOff) {
  receive(bms_, STATUS_FRAME_16S_DISCHARGE_OFF);
  EXPECT_EQ(rec_.total_voltages.size(), 1u);
}

// Largest captured frame (178 bytes)
TEST_F(AntBmsUartTest, StatusFrame20S) {
  receive(bms_, STATUS_FRAME_20S_REMAINING_TIME);
  ASSERT_EQ(rec_.total_voltages.size(), 1u);
  EXPECT_NEAR(rec_.total_voltages[0], V_20S, 0.01f);
  EXPECT_THAT(bms_.rx_buffer_, IsEmpty());
}

TEST_F(AntBmsUartTest, SettingsResponse) {
  receive(bms_, SETTINGS_RESP_CELL_HIGH_PROTECT);
  EXPECT_TRUE(rec_.dispatched());
  EXPECT_THAT(bms_.rx_buffer_, IsEmpty());
}

TEST_F(AntBmsUartTest, DeviceInfoResponse) {
  std::vector<uint8_t> data(32, 0x00);
  const std::string model = "16ZMB";
  std::copy(model.begin(), model.end(), data.begin());
  receive(bms_, build_frame(0x12, 0x026C, data));
  EXPECT_THAT(rec_.device_models, ElementsAre("16ZMB"));
}

TEST_F(AntBmsUartTest, RegisterAcknowledgement) {
  receive(bms_, REGISTER_ACK);
  EXPECT_TRUE(rec_.dispatched());
  EXPECT_THAT(bms_.rx_buffer_, IsEmpty());
}

TEST_F(AntBmsUartTest, EmptyPayload) {
  receive(bms_, build_frame(0x61, 0x0000, {}));
  EXPECT_TRUE(rec_.dispatched());
  EXPECT_THAT(bms_.rx_buffer_, IsEmpty());
}

// The data length is a single byte, so any length from 0 to 255 is a valid frame
TEST_F(AntBmsUartTest, EveryDataLength) {
  for (size_t len = 0; len <= 255; len++) {
    std::vector<uint8_t> data(len);
    for (size_t i = 0; i < len; i++)
      data[i] = uint8_t(i * 7 + len);
    receive(bms_, build_frame(0x61, 0x0000, data));
    EXPECT_TRUE(rec_.dispatched()) << "data length " << len;
    EXPECT_THAT(bms_.rx_buffer_, IsEmpty()) << "data length " << len;
    idle(bms_);
  }
}

// Bytes that look like frame delimiters inside the payload must not confuse the parser
TEST_F(AntBmsUartTest, DelimitersInsidePayload) {
  const std::vector<uint8_t> data = {0xAA, 0x55, 0x7E, 0xA1, 0x11, 0xAA, 0x55, 0xFF, 0x7E, 0x7E, 0xA1};
  receive(bms_, build_frame(0x61, 0x0000, data));
  EXPECT_TRUE(rec_.dispatched());
  receive(bms_, STATUS_FRAME_16S);
  EXPECT_EQ(rec_.total_voltages.size(), 1u);
}

// -- Fragmentation ------------------------------------------------------------

TEST_F(AntBmsUartTest, ByteByByte) {
  for (size_t i = 0; i < STATUS_FRAME_16S.size(); i++) {
    EXPECT_THAT(rec_.total_voltages, IsEmpty()) << "frame parsed before byte " << i;
    receive(bms_, {STATUS_FRAME_16S[i]});
  }
  EXPECT_EQ(rec_.total_voltages.size(), 1u);
}

TEST_F(AntBmsUartTest, EverySplitPoint) {
  for (size_t split = 1; split < STATUS_FRAME_20S_REMAINING_TIME.size(); split++) {
    UartAntBms bms;
    FrameRecorder rec(bms);
    receive(bms, std::vector<uint8_t>(STATUS_FRAME_20S_REMAINING_TIME.begin(),
                                      STATUS_FRAME_20S_REMAINING_TIME.begin() + split));
    EXPECT_THAT(rec.total_voltages, IsEmpty()) << "split at " << split;
    receive(bms, std::vector<uint8_t>(STATUS_FRAME_20S_REMAINING_TIME.begin() + split,
                                      STATUS_FRAME_20S_REMAINING_TIME.end()));
    EXPECT_EQ(rec.total_voltages.size(), 1u) << "split at " << split;
  }
}

TEST_F(AntBmsUartTest, ChunkSizes) {
  for (size_t chunk = 1; chunk <= 64; chunk++) {
    UartAntBms bms;
    FrameRecorder rec(bms);
    receive_chunked(bms, concat({STATUS_FRAME_16S, SETTINGS_RESP_CELL_HIGH_PROTECT, status_16s(5000)}), chunk);
    EXPECT_EQ(rec.total_voltages.size(), 2u) << "chunk size " << chunk;
  }
}

// Gaps shorter than the rx timeout keep the partially received frame
TEST_F(AntBmsUartTest, GapWithinRxTimeout) {
  const size_t half = STATUS_FRAME_16S.size() / 2;
  receive(bms_, std::vector<uint8_t>(STATUS_FRAME_16S.begin(), STATUS_FRAME_16S.begin() + half));
  pause(bms_, 30);
  receive(bms_, std::vector<uint8_t>(STATUS_FRAME_16S.begin() + half, STATUS_FRAME_16S.end()));
  EXPECT_EQ(rec_.total_voltages.size(), 1u);
}

// -- Consecutive frames -------------------------------------------------------

TEST_F(AntBmsUartTest, BackToBackFramesInOneBurst) {
  receive(bms_, concat({status_16s(5001), status_16s(5002), status_16s(5003)}));
  ASSERT_EQ(rec_.total_voltages.size(), 3u);
  EXPECT_NEAR(rec_.total_voltages[0], 50.01f, 0.001f);
  EXPECT_NEAR(rec_.total_voltages[1], 50.02f, 0.001f);
  EXPECT_NEAR(rec_.total_voltages[2], 50.03f, 0.001f);
}

TEST_F(AntBmsUartTest, MixedFramesInOneBurst) {
  receive(bms_, concat({REGISTER_ACK, status_16s(5001), SETTINGS_RESP_CELL_HIGH_PROTECT,
                        STATUS_FRAME_20S_REMAINING_TIME, build_frame(0x61, 0x0000, {}), status_16s(5002)}));
  ASSERT_EQ(rec_.total_voltages.size(), 3u);
  EXPECT_NEAR(rec_.total_voltages[0], 50.01f, 0.001f);
  EXPECT_NEAR(rec_.total_voltages[1], V_20S, 0.01f);
  EXPECT_NEAR(rec_.total_voltages[2], 50.02f, 0.001f);
  EXPECT_THAT(bms_.rx_buffer_, IsEmpty());
}

// The next frame starts within the same chunk that completes the previous one
TEST_F(AntBmsUartTest, FrameBoundaryInsideChunk) {
  auto stream = concat({status_16s(5001), status_16s(5002)});
  receive(bms_, std::vector<uint8_t>(stream.begin(), stream.begin() + 150));
  receive(bms_, std::vector<uint8_t>(stream.begin() + 150, stream.begin() + 160));
  receive(bms_, std::vector<uint8_t>(stream.begin() + 160, stream.end()));
  ASSERT_EQ(rec_.total_voltages.size(), 2u);
  EXPECT_NEAR(rec_.total_voltages[1], 50.02f, 0.001f);
}

// -- Corrupted frames ---------------------------------------------------------

TEST_F(AntBmsUartTest, CrcErrorDropsFrame) {
  auto frame = STATUS_FRAME_16S;
  frame[frame.size() - 4] ^= 0x01;
  receive(bms_, frame);
  EXPECT_THAT(rec_.total_voltages, IsEmpty());
  EXPECT_FALSE(rec_.dispatched());
  EXPECT_THAT(bms_.rx_buffer_, IsEmpty());
}

TEST_F(AntBmsUartTest, FrameAfterCrcErrorInSameBurst) {
  auto bad = status_16s(5001);
  bad[20] ^= 0x01;
  receive(bms_, concat({bad, status_16s(5002)}));
  ASSERT_EQ(rec_.total_voltages.size(), 1u);
  EXPECT_NEAR(rec_.total_voltages[0], 50.02f, 0.001f);
}

// A single flipped bit anywhere in the frame must never let a frame through. The next poll cycle has to be parsed
// again.
TEST_F(AntBmsUartTest, BitErrorAnywhereIsRejected) {
  const auto good = status_16s(5001);
  for (size_t pos = 0; pos < good.size(); pos++) {
    for (uint8_t mask : {0x01, 0x80}) {
      UartAntBms bms;
      FrameRecorder rec(bms);
      auto bad = good;
      bad[pos] ^= mask;
      receive(bms, bad);
      EXPECT_THAT(rec.total_voltages, IsEmpty()) << "byte " << pos << " mask " << int(mask);
      idle(bms);
      receive(bms, status_16s(5002));
      ASSERT_EQ(rec.total_voltages.size(), 1u) << "byte " << pos << " mask " << int(mask);
      EXPECT_NEAR(rec.total_voltages[0], 50.02f, 0.001f);
    }
  }
}

// The BMS stops sending in the middle of a frame. The rx timeout discards the fragment.
TEST_F(AntBmsUartTest, TruncatedFrameDiscardedByRxTimeout) {
  const auto first = status_16s(5001);
  for (size_t len = 1; len < first.size(); len++) {
    UartAntBms bms;
    FrameRecorder rec(bms);
    receive(bms, std::vector<uint8_t>(first.begin(), first.begin() + len));
    idle(bms);
    EXPECT_THAT(bms.rx_buffer_, IsEmpty()) << "truncated at " << len;
    receive(bms, status_16s(5002));
    ASSERT_EQ(rec.total_voltages.size(), 1u) << "truncated at " << len;
    EXPECT_NEAR(rec.total_voltages[0], 50.02f, 0.001f);
  }
}

TEST_F(AntBmsUartTest, ConfiguredRxTimeout) {
  bms_.set_rx_timeout(200);
  const size_t half = STATUS_FRAME_16S.size() / 2;
  receive(bms_, std::vector<uint8_t>(STATUS_FRAME_16S.begin(), STATUS_FRAME_16S.begin() + half));
  pause(bms_, 150);
  receive(bms_, std::vector<uint8_t>(STATUS_FRAME_16S.begin() + half, STATUS_FRAME_16S.end()));
  EXPECT_EQ(rec_.total_voltages.size(), 1u);

  receive(bms_, std::vector<uint8_t>(STATUS_FRAME_16S.begin(), STATUS_FRAME_16S.begin() + half));
  pause(bms_, 300);
  EXPECT_THAT(bms_.rx_buffer_, IsEmpty());
}

// Line noise between two poll cycles
TEST_F(AntBmsUartTest, NoiseBetweenPollCycles) {
  const std::vector<std::vector<uint8_t>> noises = {
      {0x00}, {0xFF, 0xFF, 0xFF}, {0x7E}, {0x7E, 0xA1}, {0x7E, 0xA1, 0x11, 0x00, 0x00, 0x8E}, {0xAA, 0x55},
  };
  for (const auto &noise : noises) {
    UartAntBms bms;
    FrameRecorder rec(bms);
    receive(bms, noise);
    idle(bms);
    receive(bms, STATUS_FRAME_16S);
    EXPECT_EQ(rec.total_voltages.size(), 1u) << "noise of " << noise.size() << " bytes";
  }
}

// -- Frames with extra section ------------------------------------------------

TEST_F(AntBmsUartTest, CapturedDeviceInfoFrame) {
  receive(bms_, DEVICE_INFO_FRAME);
  EXPECT_THAT(rec_.device_models, ElementsAre("16ZM"));
  EXPECT_THAT(bms_.rx_buffer_, IsEmpty());
}

TEST_F(AntBmsUartTest, CapturedSettingsBlock) {
  receive(bms_, SETTINGS_RESP_BLOCK_WITH_EXTRA_SECTION);
  EXPECT_TRUE(rec_.dispatched());
  EXPECT_THAT(bms_.rx_buffer_, IsEmpty());
}

// The extra section is stripped, the status frame handler gets the plain frame
TEST_F(AntBmsUartTest, StatusFrameWithExtraSection) {
  receive(bms_, with_extra_section(status_16s(5001)));
  ASSERT_EQ(rec_.total_voltages.size(), 1u);
  EXPECT_NEAR(rec_.total_voltages[0], 50.01f, 0.001f);
  EXPECT_THAT(bms_.rx_buffer_, IsEmpty());
}

// The parser used to stop after the first CRC. The remaining extra section bytes then broke the header
// detection of the next frame, which got lost.
TEST_F(AntBmsUartTest, FrameFollowingAnExtraSectionInSameBurst) {
  receive(bms_, concat({DEVICE_INFO_FRAME, status_16s(5001)}));
  EXPECT_THAT(rec_.device_models, ElementsAre("16ZM"));
  ASSERT_EQ(rec_.total_voltages.size(), 1u);
  EXPECT_NEAR(rec_.total_voltages[0], 50.01f, 0.001f);
}

TEST_F(AntBmsUartTest, EveryExtraSectionLength) {
  for (size_t len = 0; len <= 255; len++) {
    std::vector<uint8_t> extra(len);
    for (size_t i = 0; i < len; i++)
      extra[i] = uint8_t(i * 13 + len);
    UartAntBms bms;
    FrameRecorder rec(bms);
    receive(bms, concat({with_extra_section(status_16s(5001), 0x01, extra), status_16s(5002)}));
    ASSERT_EQ(rec.total_voltages.size(), 2u) << "extra length " << len;
    EXPECT_NEAR(rec.total_voltages[0], 50.01f, 0.001f);
    EXPECT_NEAR(rec.total_voltages[1], 50.02f, 0.001f);
  }
}

TEST_F(AntBmsUartTest, ExtraSectionFramesAtEveryChunkSize) {
  const auto stream = concat({DEVICE_INFO_FRAME, SETTINGS_RESP_BLOCK_WITH_EXTRA_SECTION, status_16s(5001),
                              with_extra_section(status_16s(5002)), DEVICE_INFO_FRAME});
  for (size_t chunk = 1; chunk <= 64; chunk++) {
    UartAntBms bms;
    FrameRecorder rec(bms);
    receive_chunked(bms, stream, chunk);
    EXPECT_THAT(rec.device_models, ElementsAre("16ZM", "16ZM")) << "chunk size " << chunk;
    ASSERT_EQ(rec.total_voltages.size(), 2u) << "chunk size " << chunk;
    EXPECT_NEAR(rec.total_voltages[1], 50.02f, 0.001f);
  }
}

TEST_F(AntBmsUartTest, ExtraSectionCrcErrorDropsFrame) {
  auto bad = with_extra_section(status_16s(5001));
  bad[bad.size() - 4] ^= 0x01;
  receive(bms_, concat({bad, status_16s(5002)}));
  ASSERT_EQ(rec_.total_voltages.size(), 1u);
  EXPECT_NEAR(rec_.total_voltages[0], 50.02f, 0.001f);
}

// Including the extra section marker, the extra length and the extra CRC
TEST_F(AntBmsUartTest, BitErrorInFrameWithExtraSectionIsRejected) {
  const auto good = with_extra_section(status_16s(5001));
  for (size_t pos = 0; pos < good.size(); pos++) {
    for (uint8_t mask : {0x01, 0x80}) {
      UartAntBms bms;
      FrameRecorder rec(bms);
      auto bad = good;
      bad[pos] ^= mask;
      receive(bms, bad);
      EXPECT_THAT(rec.total_voltages, IsEmpty()) << "byte " << pos << " mask " << int(mask);
      idle(bms);
      receive(bms, status_16s(5002));
      ASSERT_EQ(rec.total_voltages.size(), 1u) << "byte " << pos << " mask " << int(mask);
      EXPECT_NEAR(rec.total_voltages[0], 50.02f, 0.001f);
    }
  }
}

TEST_F(AntBmsUartTest, TruncatedFrameWithExtraSectionDiscardedByRxTimeout) {
  const auto first = with_extra_section(status_16s(5001));
  for (size_t len = 1; len < first.size(); len++) {
    UartAntBms bms;
    FrameRecorder rec(bms);
    receive(bms, std::vector<uint8_t>(first.begin(), first.begin() + len));
    idle(bms);
    EXPECT_THAT(bms.rx_buffer_, IsEmpty()) << "truncated at " << len;
    receive(bms, status_16s(5002));
    ASSERT_EQ(rec.total_voltages.size(), 1u) << "truncated at " << len;
    EXPECT_NEAR(rec.total_voltages[0], 50.02f, 0.001f);
  }
}

// After the CRC either the end of frame (0xAA 0x55) or an extra section (0xFF) follows. Frames with anything else
// are dropped.
TEST_F(AntBmsUartTest, UnknownByteAfterCrcDropsFrame) {
  auto frame = status_16s(5001);
  frame.insert(frame.end() - 2, {0x01, 0x02});
  receive(bms_, frame);
  EXPECT_THAT(rec_.total_voltages, IsEmpty());
  idle(bms_);
  receive(bms_, status_16s(5002));
  ASSERT_EQ(rec_.total_voltages.size(), 1u);
  EXPECT_NEAR(rec_.total_voltages[0], 50.02f, 0.001f);
}

// -- Poll cycles --------------------------------------------------------------

// update() sends the status request, the BMS answers after a while. The response arrives in bursts of a size
// that depends on the UART driver and the loop timing.
TEST_F(AntBmsUartTest, PollCycles) {
  static const std::vector<uint8_t> STATUS_REQUEST = {0x7E, 0xA1, 0x01, 0x00, 0x00, 0xBE, 0x18, 0x55, 0xAA, 0x55};
  static const size_t CHUNKS[] = {1, 7, 16, 64, 120, 256};

  std::vector<float> expected;
  for (uint16_t cycle = 0; cycle < 12; cycle++) {
    idle(bms_);
    bms_.update();
    EXPECT_EQ(bms_.uart_.take_tx(), STATUS_REQUEST);
    pause(bms_, 20);

    const uint16_t centivolt = 5000 + cycle;
    auto response = cycle % 2 ? with_total_voltage(STATUS_FRAME_20S_REMAINING_TIME, centivolt) : status_16s(centivolt);
    receive_chunked(bms_, response, CHUNKS[cycle % 6]);
    expected.push_back(centivolt * 0.01f);
  }

  ASSERT_EQ(rec_.total_voltages.size(), expected.size());
  for (size_t i = 0; i < expected.size(); i++)
    EXPECT_NEAR(rec_.total_voltages[i], expected[i], 0.001f) << "cycle " << i;
}

}  // namespace esphome::ant_bms::testing
