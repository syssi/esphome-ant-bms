#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>
#include "esphome/components/ant_bms/ant_bms.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/uart/uart_component.h"
#include "esphome/core/hal.h"

// UART traffic simulation for the frame parser (AntBms::loop() -> parse_ant_bms_byte_()).
//
// The BMS answers each request with a response frame. The bytes reach the UART driver in bursts: one loop() call
// drains whatever arrived since the previous call, so a frame can be split across any number of loop() calls, and
// several frames can arrive within a single call. Silence on the line longer than the rx timeout discards a
// partially received frame.

namespace esphome::ant_bms::testing {

// UART that serves injected bytes to the component under test and records what the component sends.
class MockUART : public uart::UARTComponent {
 public:
  void inject(const std::vector<uint8_t> &bytes) { this->rx_.insert(this->rx_.end(), bytes.begin(), bytes.end()); }

  size_t available() override { return this->rx_.size() - this->position_; }
  bool read_array(uint8_t *data, size_t len) override {
    if (len > this->available())
      return false;
    std::copy_n(this->rx_.data() + this->position_, len, data);
    this->position_ += len;
    return true;
  }
  bool peek_byte(uint8_t *data) override {
    if (this->available() == 0)
      return false;
    *data = this->rx_[this->position_];
    return true;
  }
  void write_array(const uint8_t *data, size_t len) override { this->tx_.insert(this->tx_.end(), data, data + len); }
  uart::UARTFlushResult flush() override { return uart::UARTFlushResult::UART_FLUSH_RESULT_ASSUMED_SUCCESS; }
#ifdef USE_UART_LOAD_SETTINGS
  void load_settings(bool dump_config) override {}
#endif

  std::vector<uint8_t> take_tx() {
    std::vector<uint8_t> tx;
    tx.swap(this->tx_);
    return tx;
  }

 protected:
  void check_logger_conflict() override {}

  std::vector<uint8_t> rx_;
  size_t position_{0};
  std::vector<uint8_t> tx_;
};

class UartAntBms : public AntBms {
 public:
  UartAntBms() { this->set_uart_parent(&this->uart_); }

  using AntBms::last_byte_;
  using AntBms::no_response_count_;
  using AntBms::rx_buffer_;

  MockUART uart_;
};

// Records everything the parser passes on to the frame handlers that can be observed from outside:
//
// - Status frames (0x11) publish the total voltage, so status frames with distinct total voltages identify exactly
//   which frames were parsed, and in which order.
// - Device info frames (0x12, address 0x026C) publish the device model.
// - Every parsed frame resets the online status tracker. dispatched() tells whether any frame was parsed since the
//   last call, independent of its function.
class FrameRecorder {
 public:
  explicit FrameRecorder(UartAntBms &bms) : bms_(bms) {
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
  UartAntBms &bms_;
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
      0x7E, 0xA1, function, uint8_t(address >> 0), uint8_t(address >> 8), uint8_t(data.size())};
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

inline std::vector<uint8_t> concat(std::initializer_list<std::vector<uint8_t>> parts) {
  std::vector<uint8_t> result;
  for (const auto &part : parts)
    result.insert(result.end(), part.begin(), part.end());
  return result;
}

// -- Traffic ------------------------------------------------------------------

// A burst of bytes arrives and is drained by a single loop() call.
inline void receive(UartAntBms &bms, const std::vector<uint8_t> &bytes) {
  bms.uart_.inject(bytes);
  bms.loop();
}

// The bytes arrive in bursts of `chunk` bytes, each drained by its own loop() call, without a pause in between.
inline void receive_chunked(UartAntBms &bms, const std::vector<uint8_t> &bytes, size_t chunk) {
  for (size_t i = 0; i < bytes.size(); i += chunk) {
    const size_t len = std::min(chunk, bytes.size() - i);
    receive(bms, std::vector<uint8_t>(bytes.begin() + i, bytes.begin() + i + len));
  }
}

// The line stays silent for `ms` milliseconds; loop() keeps running meanwhile.
inline void pause(UartAntBms &bms, uint32_t ms) {
  bms.last_byte_ -= ms;
  bms.loop();
}

// Silence well beyond the rx timeout, as between two poll cycles.
inline void idle(UartAntBms &bms) { pause(bms, 1000); }

}  // namespace esphome::ant_bms::testing
