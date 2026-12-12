#include <gtest/gtest.h>
#include <algorithm>
#include <cmath>
#include "common.h"
#include "frames_16s_status.h"
#include "frames_20s_status.h"
#include "frames_settings.h"

namespace esphome::ant_bms::testing {

// -- Total voltage ------------------------------------------------------------

TEST(AntBmsStatusDataTest, TotalVoltage) {
  TestableAntBms bms;
  sensor::Sensor total;
  bms.set_total_voltage_sensor(&total);

  bms.on_ant_bms_data(STATUS_FRAME_16S);

  EXPECT_NEAR(total.state, 52.84f, 0.01f);
}

// -- Battery strings ----------------------------------------------------------

TEST(AntBmsStatusDataTest, BatteryStrings) {
  TestableAntBms bms;
  sensor::Sensor strings;
  bms.set_battery_strings_sensor(&strings);

  bms.on_ant_bms_data(STATUS_FRAME_16S);

  EXPECT_FLOAT_EQ(strings.state, 16.0f);
}

// -- Cell voltages ------------------------------------------------------------

TEST(AntBmsStatusDataTest, CellVoltages) {
  TestableAntBms bms;
  sensor::Sensor cells[16];
  for (int i = 0; i < 16; i++)
    bms.set_cell_voltage_sensor(i, &cells[i]);

  bms.on_ant_bms_data(STATUS_FRAME_16S);

  EXPECT_NEAR(cells[0].state, 3.300f, 0.001f);   // cell 1 (min)
  EXPECT_NEAR(cells[1].state, 3.300f, 0.001f);   // cell 2
  EXPECT_NEAR(cells[2].state, 3.301f, 0.001f);   // cell 3
  EXPECT_NEAR(cells[3].state, 3.301f, 0.001f);   // cell 4
  EXPECT_NEAR(cells[4].state, 3.304f, 0.001f);   // cell 5
  EXPECT_NEAR(cells[7].state, 3.302f, 0.001f);   // cell 8
  EXPECT_NEAR(cells[15].state, 3.305f, 0.001f);  // cell 16 (max)
}

// -- Cell voltage statistics --------------------------------------------------

TEST(AntBmsStatusDataTest, CellVoltageStats) {
  TestableAntBms bms;
  sensor::Sensor min_v, max_v, min_cell, max_cell, delta, avg;
  bms.set_min_cell_voltage_sensor(&min_v);
  bms.set_max_cell_voltage_sensor(&max_v);
  bms.set_min_voltage_cell_sensor(&min_cell);
  bms.set_max_voltage_cell_sensor(&max_cell);
  bms.set_delta_cell_voltage_sensor(&delta);
  bms.set_average_cell_voltage_sensor(&avg);

  bms.on_ant_bms_data(STATUS_FRAME_16S);

  EXPECT_NEAR(min_v.state, 3.300f, 0.001f);
  EXPECT_NEAR(max_v.state, 3.305f, 0.001f);
  EXPECT_FLOAT_EQ(min_cell.state, 1.0f);
  EXPECT_FLOAT_EQ(max_cell.state, 16.0f);
  EXPECT_NEAR(delta.state, 0.005f, 0.001f);
  EXPECT_NEAR(avg.state, 3.302f, 0.001f);
}

// -- Current and SOC ----------------------------------------------------------

TEST(AntBmsStatusDataTest, CurrentAndSOC) {
  TestableAntBms bms;
  sensor::Sensor current, soc;
  bms.set_current_sensor(&current);
  bms.set_soc_sensor(&soc);

  bms.on_ant_bms_data(STATUS_FRAME_16S);

  EXPECT_NEAR(current.state, 0.3f, 0.01f);
  EXPECT_FLOAT_EQ(soc.state, 91.0f);
}

// -- Capacity -----------------------------------------------------------------

TEST(AntBmsStatusDataTest, Capacity) {
  TestableAntBms bms;
  sensor::Sensor total_cap, cap_rem, cycle_cap;
  bms.set_total_battery_capacity_setting_sensor(&total_cap);
  bms.set_capacity_remaining_sensor(&cap_rem);
  bms.set_battery_cycle_capacity_sensor(&cycle_cap);

  bms.on_ant_bms_data(STATUS_FRAME_16S);

  EXPECT_NEAR(total_cap.state, 280.0f, 0.1f);
  EXPECT_NEAR(cap_rem.state, 252.602f, 0.01f);
  EXPECT_NEAR(cycle_cap.state, 4862.65f, 0.1f);
}

// -- Power --------------------------------------------------------------------

TEST(AntBmsStatusDataTest, Power) {
  TestableAntBms bms;
  sensor::Sensor power;
  bms.set_power_sensor(&power);

  bms.on_ant_bms_data(STATUS_FRAME_16S);

  EXPECT_NEAR(power.state, 15.0f, 1.0f);
}

// -- Runtime ------------------------------------------------------------------

TEST(AntBmsStatusDataTest, TotalRuntime) {
  TestableAntBms bms;
  sensor::Sensor runtime;
  text_sensor::TextSensor runtime_fmt;
  bms.set_total_runtime_sensor(&runtime);
  bms.set_total_runtime_formatted_text_sensor(&runtime_fmt);

  bms.on_ant_bms_data(STATUS_FRAME_16S);

  EXPECT_FLOAT_EQ(runtime.state, 36591632.0f);
  EXPECT_EQ(runtime_fmt.state, "1y 58d 12h");
}

// -- Temperatures -------------------------------------------------------------

TEST(AntBmsStatusDataTest, Temperatures) {
  TestableAntBms bms;
  sensor::Sensor t[4];
  for (int i = 0; i < 4; i++)
    bms.set_temperature_sensor(i, &t[i]);

  bms.on_ant_bms_data(STATUS_FRAME_16S);

  EXPECT_FLOAT_EQ(t[0].state, 1.0f);
  EXPECT_FLOAT_EQ(t[1].state, 2.0f);
  EXPECT_FLOAT_EQ(t[2].state, 2.0f);  // mosfet temp
  EXPECT_FLOAT_EQ(t[3].state, 7.0f);  // balancer temp
}

// -- MOSFET and balancer status -----------------------------------------------

TEST(AntBmsStatusDataTest, MosfetStatus) {
  TestableAntBms bms;
  text_sensor::TextSensor charge_txt, discharge_txt, balancer_txt;
  sensor::Sensor charge_code, discharge_code, balancer_code;
  TestableSwitch charging, discharging, balancer;
  bms.set_charge_mosfet_status_text_sensor(&charge_txt);
  bms.set_discharge_mosfet_status_text_sensor(&discharge_txt);
  bms.set_balancer_status_text_sensor(&balancer_txt);
  bms.set_charge_mosfet_status_code_sensor(&charge_code);
  bms.set_discharge_mosfet_status_code_sensor(&discharge_code);
  bms.set_balancer_status_code_sensor(&balancer_code);
  bms.set_charging_switch(&charging);
  bms.set_discharging_switch(&discharging);
  bms.set_balancer_switch(&balancer);

  bms.on_ant_bms_data(STATUS_FRAME_16S);

  EXPECT_EQ(charge_txt.state, "On");
  EXPECT_EQ(discharge_txt.state, "On");
  EXPECT_EQ(balancer_txt.state, "Off");
  EXPECT_FLOAT_EQ(charge_code.state, 1.0f);
  EXPECT_FLOAT_EQ(discharge_code.state, 1.0f);
  EXPECT_FLOAT_EQ(balancer_code.state, 0.0f);
  EXPECT_TRUE(charging.state);
  EXPECT_TRUE(discharging.state);
  EXPECT_FALSE(balancer.state);
}

TEST(AntBmsStatusDataTest, MosfetStatusByteOrder) {
  // The discharge MOSFET status comes first: switching discharging off changes byte 82, not byte 83.
  TestableAntBms bms;
  text_sensor::TextSensor charge_txt, discharge_txt;
  sensor::Sensor charge_code, discharge_code;
  TestableSwitch charging, discharging;
  bms.set_charge_mosfet_status_text_sensor(&charge_txt);
  bms.set_discharge_mosfet_status_text_sensor(&discharge_txt);
  bms.set_charge_mosfet_status_code_sensor(&charge_code);
  bms.set_discharge_mosfet_status_code_sensor(&discharge_code);
  bms.set_charging_switch(&charging);
  bms.set_discharging_switch(&discharging);

  bms.on_ant_bms_data(STATUS_FRAME_16S_DISCHARGE_OFF);

  EXPECT_EQ(discharge_txt.state, "Manually turned off");
  EXPECT_FLOAT_EQ(discharge_code.state, 15.0f);
  EXPECT_FALSE(discharging.state);
  EXPECT_EQ(charge_txt.state, "On");
  EXPECT_FLOAT_EQ(charge_code.state, 1.0f);
  EXPECT_TRUE(charging.state);
}

// -- Battery status -----------------------------------------------------------

TEST(AntBmsStatusDataTest, BatteryStatus) {
  TestableAntBms bms;
  sensor::Sensor code;
  text_sensor::TextSensor txt;
  bms.set_battery_status_code_sensor(&code);
  bms.set_battery_status_text_sensor(&txt);

  bms.on_ant_bms_data(STATUS_FRAME_16S);

  EXPECT_FLOAT_EQ(code.state, 1.0f);
  EXPECT_EQ(txt.state, "Idle");
}

// -- State of health ----------------------------------------------------------

TEST(AntBmsStatusDataTest, StateOfHealth) {
  TestableAntBms bms;
  sensor::Sensor soh;
  bms.set_state_of_health_sensor(&soh);

  bms.on_ant_bms_data(STATUS_FRAME_16S);

  EXPECT_FLOAT_EQ(soh.state, 100.0f);
}

// -- Balanced cell bitmask ----------------------------------------------------

TEST(AntBmsStatusDataTest, BalancedCellBitmask) {
  TestableAntBms bms;
  sensor::Sensor bitmask;
  bms.set_balanced_cell_bitmask_sensor(&bitmask);

  bms.on_ant_bms_data(STATUS_FRAME_16S);

  EXPECT_FLOAT_EQ(bitmask.state, 0.0f);
}

// -- Protections and warnings ----------------------------------------------

TEST(AntBmsStatusDataTest, ProtectionsAndWarnings) {
  TestableAntBms bms;
  text_sensor::TextSensor protections, warnings, protections_hex, warnings_hex;
  bms.set_protections_text_sensor(&protections);
  bms.set_warnings_text_sensor(&warnings);
  bms.set_protections_bitmask_hex_text_sensor(&protections_hex);
  bms.set_warnings_bitmask_hex_text_sensor(&warnings_hex);

  bms.on_ant_bms_data(STATUS_FRAME_16S);

  // Warning bitmask 0x01800080: bits 7, 23 and 24
  EXPECT_EQ(protections.state, "");
  EXPECT_EQ(warnings.state, "Charge under temperature;Charge MOSFET on;Discharge MOSFET on");
  EXPECT_EQ(protections_hex.state, "0x0000000000000000");
  EXPECT_EQ(warnings_hex.state, "0x0000000001800080");
}

TEST(AntBmsStatusDataTest, ProtectionsAndWarnings20S) {
  TestableAntBms bms;
  text_sensor::TextSensor protections, warnings, protections_hex, warnings_hex;
  bms.set_protections_text_sensor(&protections);
  bms.set_warnings_text_sensor(&warnings);
  bms.set_protections_bitmask_hex_text_sensor(&protections_hex);
  bms.set_warnings_bitmask_hex_text_sensor(&warnings_hex);

  bms.on_ant_bms_data(STATUS_FRAME_20S_REMAINING_TIME);

  // Warning bitmask 0x05800000: bits 23, 24 and 26
  EXPECT_EQ(protections.state, "");
  EXPECT_EQ(warnings.state, "Charge MOSFET on;Discharge MOSFET on;Sleep");
  EXPECT_EQ(protections_hex.state, "0x0000000000000000");
  EXPECT_EQ(warnings_hex.state, "0x0000000005800000");
}

// Derived from STATUS_FRAME_16S: protection bits 1, 16, 34 and 63 (undefined) and warning bit 44 set.
static std::vector<uint8_t> status_frame_with_protections() {
  std::vector<uint8_t> frame = STATUS_FRAME_16S;
  frame[10] = 0x02;  // Bit 1
  frame[12] = 0x01;  // Bit 16
  frame[14] = 0x04;  // Bit 34
  frame[17] = 0x80;  // Bit 63
  frame[23] = 0x10;  // Bit 44
  return frame;
}

TEST(AntBmsStatusDataTest, ProtectionsHighWordAndUnknownBits) {
  TestableAntBms bms;
  text_sensor::TextSensor protections, warnings, protections_hex, warnings_hex;
  bms.set_protections_text_sensor(&protections);
  bms.set_warnings_text_sensor(&warnings);
  bms.set_protections_bitmask_hex_text_sensor(&protections_hex);
  bms.set_warnings_bitmask_hex_text_sensor(&warnings_hex);

  auto frame = status_frame_with_protections();
  bms.on_ant_bms_data(frame);

  EXPECT_EQ(protections.state, "Cell overvoltage;Short circuit;Charger connected;Bit 63");
  EXPECT_EQ(warnings.state, "Charge under temperature;Charge MOSFET on;Discharge MOSFET on;Forced charging");
  EXPECT_EQ(protections_hex.state, "0x8000000400010002");
  EXPECT_EQ(warnings_hex.state, "0x0000100001800080");
}

// -- Remaining time ----------------------------------------------------------

// Derived from STATUS_FRAME_16S, as sent by newer firmware: the payload is extended by the charging
// time (4 bytes), the charging time interval (4 bytes), the remaining charging time (0x00F0 = 240 min)
// and the remaining discharging time (0x0BB8 = 3000 min).
static std::vector<uint8_t> status_frame_with_remaining_time() {
  std::vector<uint8_t> frame(STATUS_FRAME_16S.begin(), STATUS_FRAME_16S.end() - 4);
  frame[5] += 12;
  const uint8_t extension[] = {0x10, 0x0E, 0x00, 0x00, 0x2C, 0x01, 0x00, 0x00, 0xF0, 0x00, 0xB8, 0x0B};
  frame.insert(frame.end(), std::begin(extension), std::end(extension));
  frame.insert(frame.end(), {0x00, 0x00, 0xAA, 0x55});
  return frame;
}

TEST(AntBmsStatusDataTest, RemainingTime) {
  TestableAntBms bms;
  sensor::Sensor charging, discharging, total;
  bms.set_remaining_charging_time_sensor(&charging);
  bms.set_remaining_discharging_time_sensor(&discharging);
  bms.set_total_voltage_sensor(&total);

  auto frame = status_frame_with_remaining_time();
  bms.on_ant_bms_data(frame);

  EXPECT_NEAR(total.state, 52.84f, 0.01f);
  EXPECT_FLOAT_EQ(charging.state, 240.0f);
  EXPECT_FLOAT_EQ(discharging.state, 3000.0f);
}

TEST(AntBmsStatusDataTest, RemainingTimeCapture) {
  TestableAntBms bms;
  sensor::Sensor charging, discharging, total, strings;
  bms.set_remaining_charging_time_sensor(&charging);
  bms.set_remaining_discharging_time_sensor(&discharging);
  bms.set_total_voltage_sensor(&total);
  bms.set_battery_strings_sensor(&strings);

  bms.on_ant_bms_data(STATUS_FRAME_20S_REMAINING_TIME);

  EXPECT_FLOAT_EQ(strings.state, 20.0f);
  EXPECT_NEAR(total.state, 84.35f, 0.01f);
  EXPECT_FLOAT_EQ(charging.state, 0.0f);
  EXPECT_FLOAT_EQ(discharging.state, 2182.0f);
}

TEST(AntBmsStatusDataTest, RemainingTimeMissingInOlderFirmware) {
  TestableAntBms bms;
  sensor::Sensor charging, discharging;
  bms.set_remaining_charging_time_sensor(&charging);
  bms.set_remaining_discharging_time_sensor(&discharging);

  bms.on_ant_bms_data(STATUS_FRAME_16S);

  EXPECT_TRUE(std::isnan(charging.state));
  EXPECT_TRUE(std::isnan(discharging.state));
}

// -- MOSFET voltages and battery type ----------------------------------------

TEST(AntBmsStatusDataTest, MosfetVoltages) {
  TestableAntBms bms;
  sensor::Sensor ds, discharge_drive, charge_drive;
  bms.set_mosfet_ds_voltage_sensor(&ds);
  bms.set_discharge_mosfet_drive_voltage_sensor(&discharge_drive);
  bms.set_charge_mosfet_drive_voltage_sensor(&charge_drive);

  bms.on_ant_bms_data(STATUS_FRAME_16S);

  EXPECT_NEAR(ds.state, 0.0f, 0.01f);
  EXPECT_NEAR(discharge_drive.state, 12.8f, 0.01f);
  EXPECT_NEAR(charge_drive.state, 12.2f, 0.01f);
}

TEST(AntBmsStatusDataTest, BatteryType) {
  TestableAntBms bms;
  text_sensor::TextSensor battery_type;
  bms.set_battery_type_text_sensor(&battery_type);

  bms.on_ant_bms_data(STATUS_FRAME_16S);

  EXPECT_EQ(battery_type.state, "Lithium iron phosphate");
}

// Derived from STATUS_FRAME_16S: battery type at byte 130 (94 + 2 * cells + 2 * temperature sensors) replaced.
static std::vector<uint8_t> status_frame_with_battery_type(uint16_t battery_type) {
  std::vector<uint8_t> frame = STATUS_FRAME_16S;
  frame[130] = battery_type >> 0;
  frame[131] = battery_type >> 8;
  return frame;
}

TEST(AntBmsStatusDataTest, MosfetVoltagesAndBatteryType20S) {
  TestableAntBms bms;
  sensor::Sensor ds, discharge_drive, charge_drive;
  text_sensor::TextSensor battery_type;
  bms.set_mosfet_ds_voltage_sensor(&ds);
  bms.set_discharge_mosfet_drive_voltage_sensor(&discharge_drive);
  bms.set_charge_mosfet_drive_voltage_sensor(&charge_drive);
  bms.set_battery_type_text_sensor(&battery_type);

  bms.on_ant_bms_data(STATUS_FRAME_20S_REMAINING_TIME);

  EXPECT_NEAR(ds.state, 0.0f, 0.01f);
  EXPECT_NEAR(discharge_drive.state, 12.9f, 0.01f);
  EXPECT_NEAR(charge_drive.state, 12.4f, 0.01f);
  EXPECT_EQ(battery_type.state, "Ternary lithium");
}

TEST(AntBmsStatusDataTest, BatteryTypeSodiumAndUnknown) {
  TestableAntBms bms;
  text_sensor::TextSensor battery_type;
  bms.set_battery_type_text_sensor(&battery_type);

  auto sodium = status_frame_with_battery_type(0xFAF6);
  bms.on_ant_bms_data(sodium);
  EXPECT_EQ(battery_type.state, "Sodium-ion");

  auto unknown = status_frame_with_battery_type(0xFAF7);
  bms.on_ant_bms_data(unknown);
  EXPECT_EQ(battery_type.state, "Unknown");

  auto below = status_frame_with_battery_type(0xFAF0);
  bms.on_ant_bms_data(below);
  EXPECT_EQ(battery_type.state, "Unknown");
}

// -- Accumulated capacity -----------------------------------------------------

TEST(AntBmsStatusDataTest, AccumulatedCapacity) {
  TestableAntBms bms;
  sensor::Sensor dis_cap, chg_cap;
  bms.set_total_discharging_capacity_sensor(&dis_cap);
  bms.set_total_charging_capacity_sensor(&chg_cap);

  bms.on_ant_bms_data(STATUS_FRAME_16S);

  EXPECT_NEAR(dis_cap.state, 3902.649f, 0.01f);
  EXPECT_NEAR(chg_cap.state, 5822.651f, 0.01f);
}

// -- Accumulated time ---------------------------------------------------------

TEST(AntBmsStatusDataTest, AccumulatedTime) {
  TestableAntBms bms;
  sensor::Sensor dis_time, chg_time;
  text_sensor::TextSensor dis_fmt, chg_fmt;
  bms.set_total_discharging_time_sensor(&dis_time);
  bms.set_total_charging_time_sensor(&chg_time);
  bms.set_total_discharging_time_formatted_text_sensor(&dis_fmt);
  bms.set_total_charging_time_formatted_text_sensor(&chg_fmt);

  bms.on_ant_bms_data(STATUS_FRAME_16S);

  EXPECT_FLOAT_EQ(dis_time.state, 4402650.0f);
  EXPECT_FLOAT_EQ(chg_time.state, 4830952.0f);
  EXPECT_EQ(dis_fmt.state, "50d 22h");
  EXPECT_EQ(chg_fmt.state, "55d 21h");
}

// -- Device info --------------------------------------------------------------

TEST(AntBmsDeviceInfoTest, DeviceModel) {
  TestableAntBms bms;
  text_sensor::TextSensor model, version;
  bms.set_device_model_text_sensor(&model);
  bms.set_software_version_text_sensor(&version);

  bms.on_ant_bms_data(DEVICE_INFO_FRAME);

  EXPECT_EQ(model.state, "16ZM");
  EXPECT_EQ(version.state, "16ZMUB00-211026A");
}

// -- Null sensors do not crash ------------------------------------------------

TEST(AntBmsStatusDataTest, NullSensorsDoNotCrash) {
  TestableAntBms bms;
  bms.on_ant_bms_data(STATUS_FRAME_16S);
}

// -- Short frame is ignored ---------------------------------------------------

TEST(AntBmsStatusDataTest, ShortStatusFrameIgnored) {
  TestableAntBms bms;
  sensor::Sensor total;
  bms.set_total_voltage_sensor(&total);

  bms.on_ant_bms_data({0x7E, 0xA1, 0x11});

  EXPECT_TRUE(std::isnan(total.state));
}

// Bytes 8 (temperature sensors) and 9 (cells) define the frame layout. Frames whose counts would
// overflow the sensor arrays or the buffer must be rejected.
static std::vector<uint8_t> status_frame_with_counts(uint8_t temperature_sensors, uint8_t cells) {
  std::vector<uint8_t> frame = STATUS_FRAME_16S;
  frame[8] = temperature_sensors;
  frame[9] = cells;
  return frame;
}

TEST(AntBmsStatusDataTest, TooManyCellsIgnored) {
  TestableAntBms bms;
  sensor::Sensor total, strings;
  bms.set_total_voltage_sensor(&total);
  bms.set_battery_strings_sensor(&strings);

  bms.on_ant_bms_data(status_frame_with_counts(2, 0xFF));

  EXPECT_TRUE(std::isnan(total.state));
  EXPECT_TRUE(std::isnan(strings.state));
}

TEST(AntBmsStatusDataTest, TooManyTemperatureSensorsIgnored) {
  TestableAntBms bms;
  sensor::Sensor total;
  bms.set_total_voltage_sensor(&total);

  bms.on_ant_bms_data(status_frame_with_counts(5, 16));

  EXPECT_TRUE(std::isnan(total.state));
}

TEST(AntBmsStatusDataTest, CountsExceedingFrameLengthIgnored) {
  TestableAntBms bms;
  sensor::Sensor total;
  bms.set_total_voltage_sensor(&total);

  // 32 cells and 4 temperature sensors need 180 bytes, the frame has 152.
  bms.on_ant_bms_data(status_frame_with_counts(4, 32));

  EXPECT_TRUE(std::isnan(total.state));
}

TEST(AntBmsDeviceInfoTest, ShortDeviceInfoFrameIgnored) {
  TestableAntBms bms;
  text_sensor::TextSensor model;
  bms.set_device_model_text_sensor(&model);

  bms.on_ant_bms_data({0x7E, 0xA1, 0x12});

  EXPECT_EQ(model.state, "");
}

// -- Frame layout with extra section -------------------------------------------

// Appends an extra section (FF 01 00 04 + 4 data bytes + CRC) to a plain frame, as the BMS does for some responses.
static std::vector<uint8_t> with_extra_section(const std::vector<uint8_t> &plain) {
  std::vector<uint8_t> frame(plain.begin(), plain.end() - 2);
  const size_t extra_start = frame.size();
  frame.insert(frame.end(), {0xFF, 0x01, 0x00, 0x04, 0x32, 0x01, 0x03, 0x00});
  uint16_t crc = TestableAntBms::crc16(frame.data() + extra_start, frame.size() - extra_start);
  frame.push_back(crc >> 0);
  frame.push_back(crc >> 8);
  frame.insert(frame.end(), {0xAA, 0x55});
  return frame;
}

TEST(AntBmsFrameLayoutTest, StatusFrameWithExtraSection) {
  TestableAntBms bms;
  sensor::Sensor total, strings;
  bms.set_total_voltage_sensor(&total);
  bms.set_battery_strings_sensor(&strings);

  auto frame = with_extra_section(STATUS_FRAME_16S);
  ASSERT_EQ(frame.size(), STATUS_FRAME_16S.size() + 10);
  bms.feed(frame);

  EXPECT_NEAR(total.state, 52.84f, 0.01f);
  EXPECT_FLOAT_EQ(strings.state, 16.0f);
}

TEST(AntBmsFrameLayoutTest, ExtraSectionWithInvalidCrcIgnored) {
  TestableAntBms bms;
  sensor::Sensor total;
  bms.set_total_voltage_sensor(&total);

  auto frame = with_extra_section(STATUS_FRAME_16S);
  frame[frame.size() - 4] ^= 0xFF;
  bms.feed(frame);

  EXPECT_TRUE(std::isnan(total.state));
}

TEST(AntBmsFrameLayoutTest, InvalidFrameEndIgnored) {
  TestableAntBms bms;
  sensor::Sensor total;
  bms.set_total_voltage_sensor(&total);

  std::vector<uint8_t> frame = STATUS_FRAME_16S;
  frame[frame.size() - 2] = 0x00;
  bms.feed(frame);

  EXPECT_TRUE(std::isnan(total.state));
}

TEST(AntBmsFrameLayoutTest, SettingsBlockWithExtraSection) {
  TestableAntBms bms;
  binary_sensor::BinarySensor online;
  bms.set_online_status_binary_sensor(&online);

  bms.feed(SETTINGS_RESP_BLOCK_WITH_EXTRA_SECTION);

  EXPECT_TRUE(online.state);
}

// The parser used to stop after the first CRC. The remaining extra section bytes then broke the header
// detection of the next frame, which got lost.
TEST(AntBmsFrameLayoutTest, FrameFollowingAnExtraSectionIsParsed) {
  TestableAntBms bms;
  sensor::Sensor total;
  text_sensor::TextSensor model;
  bms.set_total_voltage_sensor(&total);
  bms.set_device_model_text_sensor(&model);

  std::vector<uint8_t> stream = DEVICE_INFO_FRAME;
  stream.insert(stream.end(), STATUS_FRAME_16S.begin(), STATUS_FRAME_16S.end());
  bms.feed(stream);

  EXPECT_EQ(model.state, "16ZM");
  EXPECT_NEAR(total.state, 52.84f, 0.01f);
}

TEST(AntBmsFrameLayoutTest, PlainStatusFrameParsed) {
  TestableAntBms bms;
  sensor::Sensor total;
  bms.set_total_voltage_sensor(&total);

  bms.feed(STATUS_FRAME_16S);

  EXPECT_NEAR(total.state, 52.84f, 0.01f);
}

// -- Frame builder ------------------------------------------------------------

TEST(AntBmsFrameBuilderTest, CurrentZero) {
  auto frame = AntBms::build_frame(0x51, 0x08, 0x0000);
  std::vector<uint8_t> expected = {0x7e, 0xa1, 0x51, 0x08, 0x00, 0x00, 0x08, 0xe7, 0xaa, 0x55};
  EXPECT_EQ(std::vector<uint8_t>(frame.begin(), frame.end()), expected);
}

TEST(AntBmsFrameBuilderTest, Restart) {
  auto frame = AntBms::build_frame(0x51, 0x09, 0x0000);
  std::vector<uint8_t> expected = {0x7e, 0xa1, 0x51, 0x09, 0x00, 0x00, 0x59, 0x27, 0xaa, 0x55};
  EXPECT_EQ(std::vector<uint8_t>(frame.begin(), frame.end()), expected);
}

TEST(AntBmsFrameBuilderTest, Shutdown) {
  auto frame = AntBms::build_frame(0x51, 0x0b, 0x0000);
  std::vector<uint8_t> expected = {0x7e, 0xa1, 0x51, 0x0b, 0x00, 0x00, 0xf8, 0xe7, 0xaa, 0x55};
  EXPECT_EQ(std::vector<uint8_t>(frame.begin(), frame.end()), expected);
}

TEST(AntBmsFrameBuilderTest, FactoryReset) {
  auto frame = AntBms::build_frame(0x51, 0x0c, 0x0000);
  std::vector<uint8_t> expected = {0x7e, 0xa1, 0x51, 0x0c, 0x00, 0x00, 0x49, 0x26, 0xaa, 0x55};
  EXPECT_EQ(std::vector<uint8_t>(frame.begin(), frame.end()), expected);
}

TEST(AntBmsFrameBuilderTest, ClearSystemLog) {
  auto frame = AntBms::build_frame(0x51, 0x0f, 0x0000);
  std::vector<uint8_t> expected = {0x7e, 0xa1, 0x51, 0x0f, 0x00, 0x00, 0xb9, 0x26, 0xaa, 0x55};
  EXPECT_EQ(std::vector<uint8_t>(frame.begin(), frame.end()), expected);
}

TEST(AntBmsFrameBuilderTest, BluetoothInitialization) {
  auto frame = AntBms::build_frame(0x51, 0x10, 0x0000);
  std::vector<uint8_t> expected = {0x7e, 0xa1, 0x51, 0x10, 0x00, 0x00, 0x88, 0xe0, 0xaa, 0x55};
  EXPECT_EQ(std::vector<uint8_t>(frame.begin(), frame.end()), expected);
}

TEST(AntBmsFrameBuilderTest, BluetoothOff) {
  auto frame = AntBms::build_frame(0x51, 0x1c, 0x0000);
  std::vector<uint8_t> expected = {0x7e, 0xa1, 0x51, 0x1c, 0x00, 0x00, 0x48, 0xe3, 0xaa, 0x55};
  EXPECT_EQ(std::vector<uint8_t>(frame.begin(), frame.end()), expected);
}

TEST(AntBmsFrameBuilderTest, BluetoothOn) {
  auto frame = AntBms::build_frame(0x51, 0x1d, 0x0000);
  std::vector<uint8_t> expected = {0x7e, 0xa1, 0x51, 0x1d, 0x00, 0x00, 0x19, 0x23, 0xaa, 0x55};
  EXPECT_EQ(std::vector<uint8_t>(frame.begin(), frame.end()), expected);
}

TEST(AntBmsFrameBuilderTest, ClearDischargeCycleAh) {
  auto frame = AntBms::build_frame(0x51, 0x20, 0x0000);
  std::vector<uint8_t> expected = {0x7e, 0xa1, 0x51, 0x20, 0x00, 0x00, 0x88, 0xef, 0xaa, 0x55};
  EXPECT_EQ(std::vector<uint8_t>(frame.begin(), frame.end()), expected);
}

TEST(AntBmsFrameBuilderTest, ClearChargeCycleAh) {
  auto frame = AntBms::build_frame(0x51, 0x21, 0x0000);
  std::vector<uint8_t> expected = {0x7e, 0xa1, 0x51, 0x21, 0x00, 0x00, 0xd9, 0x2f, 0xaa, 0x55};
  EXPECT_EQ(std::vector<uint8_t>(frame.begin(), frame.end()), expected);
}

TEST(AntBmsFrameBuilderTest, ClearDischargeTime) {
  auto frame = AntBms::build_frame(0x51, 0x22, 0x0000);
  std::vector<uint8_t> expected = {0x7e, 0xa1, 0x51, 0x22, 0x00, 0x00, 0x29, 0x2f, 0xaa, 0x55};
  EXPECT_EQ(std::vector<uint8_t>(frame.begin(), frame.end()), expected);
}

TEST(AntBmsFrameBuilderTest, ClearChargeTime) {
  auto frame = AntBms::build_frame(0x51, 0x23, 0x0000);
  std::vector<uint8_t> expected = {0x7e, 0xa1, 0x51, 0x23, 0x00, 0x00, 0x78, 0xef, 0xaa, 0x55};
  EXPECT_EQ(std::vector<uint8_t>(frame.begin(), frame.end()), expected);
}

TEST(AntBmsFrameBuilderTest, ClearRunningTime) {
  auto frame = AntBms::build_frame(0x51, 0x24, 0x0000);
  std::vector<uint8_t> expected = {0x7e, 0xa1, 0x51, 0x24, 0x00, 0x00, 0xc9, 0x2e, 0xaa, 0x55};
  EXPECT_EQ(std::vector<uint8_t>(frame.begin(), frame.end()), expected);
}

TEST(AntBmsFrameBuilderTest, ClearProtectTime) {
  auto frame = AntBms::build_frame(0x51, 0x25, 0x0000);
  std::vector<uint8_t> expected = {0x7e, 0xa1, 0x51, 0x25, 0x00, 0x00, 0x98, 0xee, 0xaa, 0x55};
  EXPECT_EQ(std::vector<uint8_t>(frame.begin(), frame.end()), expected);
}

TEST(AntBmsFrameBuilderTest, ResetHardware) {
  auto frame = AntBms::build_frame(0x51, 0x2a, 0x0000);
  std::vector<uint8_t> expected = {0x7e, 0xa1, 0x51, 0x2a, 0x00, 0x00, 0xa8, 0xed, 0xaa, 0x55};
  EXPECT_EQ(std::vector<uint8_t>(frame.begin(), frame.end()), expected);
}

TEST(AntBmsFrameBuilderTest, SaveCustomerData) {
  auto frame = AntBms::build_frame(0x51, 0x2c, 0x0000);
  std::vector<uint8_t> expected = {0x7e, 0xa1, 0x51, 0x2c, 0x00, 0x00, 0x48, 0xec, 0xaa, 0x55};
  EXPECT_EQ(std::vector<uint8_t>(frame.begin(), frame.end()), expected);
}

// -- Settings register tests (all 57 registers) -------------------------------

struct AntBmsSettingsTest : ::testing::TestWithParam<SettingsRegisterCase> {};

TEST_P(AntBmsSettingsTest, RequestFrameIsCorrect) {
  const auto &p = GetParam();
  auto frame = AntBms::build_settings_frame(p.address, p.data_len);
  EXPECT_EQ(std::vector<uint8_t>(frame.begin(), frame.end()),
            std::vector<uint8_t>(p.request_frame.begin(), p.request_frame.end()));
}

TEST_P(AntBmsSettingsTest, ResponseDoesNotCrash) {
  const auto &p = GetParam();
  TestableAntBms bms;
  // on_ant_bms_data() skips CRC check, so placeholder bytes suffice
  std::vector<uint8_t> frame = {0x7E, 0xA1, 0x12, uint8_t(p.address), uint8_t(p.address >> 8), p.data_len};
  for (int i = 0; i < p.data_len; i++)
    frame.push_back(0x00);
  frame.insert(frame.end(), {0x00, 0x00, 0xAA, 0x55});
  bms.on_ant_bms_data(frame);
}

INSTANTIATE_TEST_SUITE_P(AllRegisters, AntBmsSettingsTest, ::testing::ValuesIn(SETTINGS_REGISTER_CASES),
                         [](const ::testing::TestParamInfo<SettingsRegisterCase> &info) {
                           return std::string(info.param.name);
                         });

// -- Settings response decoding -----------------------------------------------

TEST(AntBmsSettingsResponseTest, CellOvervoltageProtectionResponseDoesNotCrash) {
  TestableAntBms bms;
  bms.on_ant_bms_data(SETTINGS_RESP_CELL_HIGH_PROTECT);
}

TEST(AntBmsSettingsResponseTest, SettingsResponseDoesNotAffectStatusSensors) {
  TestableAntBms bms;
  sensor::Sensor total_voltage;
  bms.set_total_voltage_sensor(&total_voltage);

  bms.on_ant_bms_data(SETTINGS_RESP_CELL_HIGH_PROTECT);

  EXPECT_TRUE(std::isnan(total_voltage.state));
}

TEST(AntBmsSettingsResponseTest, DeviceInfoStillRoutedCorrectly) {
  TestableAntBms bms;
  text_sensor::TextSensor model;
  bms.set_device_model_text_sensor(&model);

  bms.on_ant_bms_data(DEVICE_INFO_FRAME);

  EXPECT_EQ(model.state, "16ZM");
}

}  // namespace esphome::ant_bms::testing
