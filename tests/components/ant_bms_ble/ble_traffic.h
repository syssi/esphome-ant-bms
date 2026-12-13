#pragma once
#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>
#include "esphome/components/ant_bms_ble/ant_bms_ble.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"

// BLE traffic simulation for the frame assembler (AntBmsBle::assemble()).
//
// The BMS sends each response frame as a series of GATT notifications. A notification carries at most ATT_MTU - 3
// bytes: 20 bytes with the default MTU of 23, up to 244 bytes after an MTU exchange. Notifications can get lost.

namespace esphome::ant_bms_ble::testing {

// Typical notification payload sizes: default MTU, two common negotiated MTUs, maximum BLE 4.2+ data length
static constexpr size_t NOTIFICATION_SIZES[] = {20, 64, 128, 244};

class BleAntBmsBle : public AntBmsBle {
 public:
  void update() override {}

  using AntBmsBle::frame_buffer_;
  using AntBmsBle::no_response_count_;
};

// Records everything the assembler passes on to the frame handlers that can be observed from outside:
//
// - Status frames (0x11) publish the total voltage, so status frames with distinct total voltages identify exactly
//   which frames were parsed, and in which order.
// - Device info frames (0x12, address 0x026C) publish the device model.
// - Every parsed frame resets the online status tracker. dispatched() tells whether any frame was parsed since the
//   last call, independent of its function.
class FrameRecorder {
 public:
  explicit FrameRecorder(BleAntBmsBle &bms) : bms_(bms) {
    bms.set_total_voltage_sensor(&this->total_voltage_);
    bms.set_device_model_text_sensor(&this->device_model_);
    bms.set_online_status_binary_sensor(&this->online_);
    this->total_voltage_.add_on_state_callback([this](float state) { this->total_voltages.push_back(state); });
    this->device_model_.add_on_state_callback(
        [this](const std::string &state) { this->device_models.push_back(state); });
    this->arm();
  }

  // Marks the online status tracker; a parsed frame resets it to zero.
  void arm() { this->bms_.no_response_count_ = 3; }
  bool dispatched() {
    bool result = this->bms_.no_response_count_ == 0;
    this->arm();
    return result;
  }

  std::vector<float> total_voltages;
  std::vector<std::string> device_models;

 protected:
  BleAntBmsBle &bms_;
  sensor::Sensor total_voltage_;
  text_sensor::TextSensor device_model_;
  binary_sensor::BinarySensor online_;
};

// -- Frames -------------------------------------------------------------------

// CRC-16/MODBUS (polynomial 0xA001 reflected, initial value 0xFFFF). Implemented independently of the component so
// the tests don't share a bug with it.
inline uint16_t modbus_crc16(const uint8_t *data, size_t len) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; bit++)
      crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
  }
  return crc;
}

// Response frame:
//   0x7E 0xA1 function addr_lo addr_hi data_len data... crc_lo crc_hi 0xAA 0x55
// The CRC covers the bytes from 0xA1 up to the last data byte.
inline std::vector<uint8_t> build_frame(uint8_t function, uint16_t address, const std::vector<uint8_t> &data) {
  std::vector<uint8_t> frame = {
      0x7E, 0xA1, function, uint8_t(address >> 0), uint8_t(address >> 8), uint8_t(data.size()),
  };
  frame.insert(frame.end(), data.begin(), data.end());
  uint16_t crc = modbus_crc16(frame.data() + 1, frame.size() - 1);
  frame.push_back(crc >> 0);
  frame.push_back(crc >> 8);
  frame.push_back(0xAA);
  frame.push_back(0x55);
  return frame;
}

// Recomputes the CRC of a frame after its payload was modified.
inline std::vector<uint8_t> with_valid_crc(std::vector<uint8_t> frame) {
  uint16_t crc = modbus_crc16(frame.data() + 1, frame.size() - 5);
  frame[frame.size() - 4] = crc >> 0;
  frame[frame.size() - 3] = crc >> 8;
  return frame;
}

// Status frame with the total voltage (unit 0.01 V) replaced, to tell status frames apart.
inline std::vector<uint8_t> with_total_voltage(std::vector<uint8_t> frame, uint16_t centivolt) {
  const size_t pos = 38 + 2 * (size_t(frame[8]) + frame[9]);
  frame[pos + 0] = centivolt >> 0;
  frame[pos + 1] = centivolt >> 8;
  return with_valid_crc(frame);
}

// Frame with extra section, as some firmware versions append it to device info and settings responses:
//   ... crc_lo crc_hi 0xFF status 0x00 extra_len extra... extra_crc_lo extra_crc_hi 0xAA 0x55
// The extra CRC covers the extra section from 0xFF up to the last extra byte.
inline std::vector<uint8_t> with_extra_section(const std::vector<uint8_t> &plain, uint8_t status = 0x01,
                                               const std::vector<uint8_t> &extra = {0x32, 0x01, 0x03, 0x00}) {
  std::vector<uint8_t> frame(plain.begin(), plain.end() - 2);
  const size_t extra_start = frame.size();
  frame.insert(frame.end(), {0xFF, status, 0x00, uint8_t(extra.size())});
  frame.insert(frame.end(), extra.begin(), extra.end());
  uint16_t crc = modbus_crc16(frame.data() + extra_start, frame.size() - extra_start);
  frame.push_back(crc >> 0);
  frame.push_back(crc >> 8);
  frame.push_back(0xAA);
  frame.push_back(0x55);
  return frame;
}

// -- Traffic ------------------------------------------------------------------

// Splits a frame into notifications of at most `size` bytes, as the BMS sends it.
inline std::vector<std::vector<uint8_t>> split(const std::vector<uint8_t> &frame, size_t size) {
  std::vector<std::vector<uint8_t>> notifications;
  for (size_t i = 0; i < frame.size(); i += size) {
    const size_t len = std::min(size, frame.size() - i);
    notifications.emplace_back(frame.begin() + i, frame.begin() + i + len);
  }
  return notifications;
}

inline void notify(BleAntBmsBle &bms, const std::vector<uint8_t> &notification) {
  bms.assemble(notification.data(), notification.size());
}

inline void notify_all(BleAntBmsBle &bms, const std::vector<std::vector<uint8_t>> &notifications) {
  for (const auto &notification : notifications)
    notify(bms, notification);
}

// Sends a frame as notifications of at most `size` bytes.
inline void send_frame(BleAntBmsBle &bms, const std::vector<uint8_t> &frame, size_t size) {
  notify_all(bms, split(frame, size));
}

}  // namespace esphome::ant_bms_ble::testing
