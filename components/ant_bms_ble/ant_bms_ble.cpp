#include "ant_bms_ble.h"
#include "esphome/core/log.h"
#include "esphome/core/helpers.h"
#include <array>

// Fallback for ESPHome < 2026.10.0
#ifndef ESPHOME_LOG_TAG
#define ESPHOME_LOG_TAG(name, tag) static const char *const name = tag
#endif

namespace esphome::ant_bms_ble {

ESPHOME_LOG_TAG(TAG, "ant_bms_ble");

static constexpr size_t MAX_HEX_DUMP_BYTES = 100;

static void log_hex_chunked(const char *tag, const uint8_t *data, size_t size) {
  char buf[format_hex_pretty_size(100)];
  for (size_t i = 0; i < size; i += 100) {
    size_t len = std::min<size_t>(100, size - i);
    ESP_LOGVV(tag, "  %s", format_hex_pretty_to(buf, sizeof(buf), data + i, len, '.'));
  }
}

static const uint8_t MAX_NO_RESPONSE_COUNT = 10;

static const uint16_t ANT_BMS_SERVICE_UUID = 0xFFE0;
static const uint16_t ANT_BMS_CHARACTERISTIC_UUID = 0xFFE1;  // Handle 0x10

// Largest possible frame: 6 header bytes + 255 data bytes + 2 CRC + 4 extra header bytes + 255 extra bytes + 2 CRC +
// 2 end bytes
static const uint16_t MAX_RESPONSE_SIZE = 526;
// Smallest possible frame: 6 header bytes + 0 data bytes + 2 CRC + 2 end bytes
static const uint16_t MIN_RESPONSE_SIZE = 10;

static const uint8_t ANT_PKT_START_1 = 0x7E;
static const uint8_t ANT_PKT_START_2 = 0xA1;
static const uint8_t ANT_PKT_END_1 = 0xAA;
static const uint8_t ANT_PKT_END_2 = 0x55;

// Response frame layouts
//
// Plain frame:
//   0x7E 0xA1 function addr_lo addr_hi data_len data... crc_lo crc_hi 0xAA 0x55
//
// Frame with extra section (appended by some firmware versions, e.g. to device info and settings responses):
//   0x7E 0xA1 function addr_lo addr_hi data_len data... crc_lo crc_hi
//   0xFF status 0x00 extra_len extra... extra_crc_lo extra_crc_hi 0xAA 0x55
//
// The first CRC covers bytes 1 ... 5 + data_len, the extra CRC covers the extra section header and data.
// The extra section is a position marker of the BMS (last served address, page, group). It isn't used.
static const uint8_t ANT_EXTRA_SECTION_START = 0xFF;

static const uint8_t ANT_FRAME_TYPE_STATUS = 0x11;
static const uint8_t ANT_FRAME_TYPE_DEVICE_INFO = 0x12;
static const uint8_t ANT_FRAME_TYPE_SYSTEM_LOG = 0x13;
static const uint8_t ANT_FRAME_TYPE_CHIP_ID = 0x14;
static const uint8_t ANT_FRAME_TYPE_SYSTEM_INFO = 0x15;
static const uint8_t ANT_FRAME_TYPE_GPS_DATA = 0x16;
static const uint8_t ANT_FRAME_TYPE_UNKNOWN1 = 0x42;
static const uint8_t ANT_FRAME_TYPE_AUTHENTICATION = 0x43;
static const uint8_t ANT_FRAME_TYPE_WRITE_REGISTER_ACK = 0x61;

static const uint8_t ANT_COMMAND_STATUS = 0x01;
static const uint8_t ANT_COMMAND_DEVICE_INFO = 0x02;
static const uint8_t ANT_COMMAND_WRITE_REGISTER = 0x51;

static const uint8_t CHARGE_MOSFET_STATUS_SIZE = 21;
static constexpr const char *const CHARGE_MOSFET_STATUS[CHARGE_MOSFET_STATUS_SIZE] = {
    "Off",                           // 0x00
    "On",                            // 0x01
    "Overcharge protection",         // 0x02
    "Over current protection",       // 0x03
    "Battery full",                  // 0x04
    "Total overpressure",            // 0x05
    "Battery over temperature",      // 0x06
    "MOSFET over temperature",       // 0x07
    "Abnormal current",              // 0x08
    "Balanced line dropped string",  // 0x09
    "Motherboard over temperature",  // 0x0A
    "Reserved",                      // 0x0B
    "Open failed",                   // 0x0C
    "Discharge MOSFET abnormality",  // 0x0D
    "Waiting",                       // 0x0E
    "Manually turned off",           // 0x0F
    "Two level exceed voltage",      // 0x10
    "Low temperature protection",    // 0x11
    "Voltage difference exceeded",   // 0x12
    "Reserved",                      // 0x13
    "Self detect error",             // 0x14
};

static const uint8_t DISCHARGE_MOSFET_STATUS_SIZE = 20;
static constexpr const char *const DISCHARGE_MOSFET_STATUS[DISCHARGE_MOSFET_STATUS_SIZE] = {
    "Off",                           // 0x00
    "On",                            // 0x01
    "Overdischarge protection",      // 0x02
    "Over current protection",       // 0x03
    "Two current exceeded",          // 0x04
    "Total pressure undervoltage",   // 0x05
    "Battery over temperature",      // 0x06
    "MOSFET over temperature",       // 0x07
    "Abnormal current",              // 0x08
    "Balanced line dropped string",  // 0x09
    "Motherboard over temperature",  // 0x0A
    "Charge MOSFET on",              // 0x0B
    "Short circuit protection",      // 0x0C
    "Discharge MOSFET abnormality",  // 0x0D
    "Open failed",                   // 0x0E
    "Manually turned off",           // 0x0F
    "Two level low voltage",         // 0x10
    "Low temperature protection",    // 0x11
    "Voltage difference exceeded",   // 0x12
    "Self detect error",             // 0x13
};

static const uint8_t BATTERY_STATUS_SIZE = 6;
static constexpr const char *const BATTERY_STATUS[BATTERY_STATUS_SIZE] = {
    "Unknown",    // 0x00
    "Idle",       // 0x01
    "Charge",     // 0x02
    "Discharge",  // 0x03
    "Standby",    // 0x04
    "Error",      // 0x05
};

static const uint8_t BALANCER_STATUS_SIZE = 11;
static constexpr const char *const BALANCER_STATUS[BALANCER_STATUS_SIZE] = {
    "Off",                                   // 0x00
    "Exceeds the limit equilibrium",         // 0x01
    "Charge differential pressure balance",  // 0x02
    "Balanced over temperature",             // 0x03
    "Automatic equalization",                // 0x04
    "Unknown",                               // 0x05
    "Unknown",                               // 0x06
    "Unknown",                               // 0x07
    "Unknown",                               // 0x08
    "Unknown",                               // 0x09
    "Motherboard over temperature",          // 0x0A
};

static const uint8_t PROTECTIONS_SIZE = 45;
static constexpr const char *const PROTECTIONS[PROTECTIONS_SIZE] = {
    "Cell type",                               // Bit 0
    "Cell overvoltage",                        // Bit 1
    "Cell overvoltage level 2",                // Bit 2
    "Pack overvoltage",                        // Bit 3
    "Cell undervoltage",                       // Bit 4
    "Cell undervoltage level 2",               // Bit 5
    "Pack undervoltage",                       // Bit 6
    "Cell voltage difference",                 // Bit 7
    "Charge over temperature",                 // Bit 8
    "Discharge over temperature",              // Bit 9
    "MOSFET over temperature",                 // Bit 10
    "Charge under temperature",                // Bit 11
    "Discharge under temperature",             // Bit 12
    "Charge overcurrent",                      // Bit 13
    "Discharge overcurrent",                   // Bit 14
    "Discharge overcurrent level 2",           // Bit 15
    "Short circuit",                           // Bit 16
    "Discharge MOSFET 1 manually turned off",  // Bit 17
    "Discharge MOSFET 2 manually turned off",  // Bit 18
    "Discharge MOSFET 3 manually turned off",  // Bit 19
    "Discharge MOSFET 4 manually turned off",  // Bit 20
    "Charge MOSFET 1 manually turned off",     // Bit 21
    "Charge MOSFET 2 manually turned off",     // Bit 22
    "Charge MOSFET 3 manually turned off",     // Bit 23
    "Charge MOSFET 4 manually turned off",     // Bit 24
    "Open wire",                               // Bit 25
    "Current error",                           // Bit 26
    "Discharge MOSFET error",                  // Bit 27
    "Charge MOSFET error",                     // Bit 28
    "Internal communication error",            // Bit 29
    "Precharge failure",                       // Bit 30
    "Starting",                                // Bit 31
    "Check 1",                                 // Bit 32
    "Check 2",                                 // Bit 33
    "Charger connected",                       // Bit 34
    "DTU lost",                                // Bit 35
    "Ignition prevention",                     // Bit 36
    "Check 3",                                 // Bit 37
    "Firmware upgrade required",               // Bit 38
    "Relay precharge failure",                 // Bit 39
    "Relay stuck",                             // Bit 40
    "Abnormal discharge fuse",                 // Bit 41
    "Abnormal charge fuse",                    // Bit 42
    "Module lost",                             // Bit 43
    "Device expired",                          // Bit 44
};

static const uint8_t WARNINGS_SIZE = 45;
static constexpr const char *const WARNINGS[WARNINGS_SIZE] = {
    "Cell overvoltage",              // Bit 0
    "Pack overvoltage",              // Bit 1
    "Cell undervoltage",             // Bit 2
    "Pack undervoltage",             // Bit 3
    "Cell voltage difference",       // Bit 4
    "Charge over temperature",       // Bit 5
    "Discharge over temperature",    // Bit 6
    "Charge under temperature",      // Bit 7
    "Discharge under temperature",   // Bit 8
    "MOSFET over temperature",       // Bit 9
    "Charge overcurrent",            // Bit 10
    "Discharge overcurrent",         // Bit 11
    "Low SOC level 1",               // Bit 12
    "Low SOC level 2",               // Bit 13
    "Wrong cell voltage",            // Bit 14
    "Wrong cell count",              // Bit 15
    "Precharge failure",             // Bit 16
    "Battery full",                  // Bit 17
    "Charging",                      // Bit 18
    "Discharging",                   // Bit 19
    "CAN charger input",             // Bit 20
    "RS485 charger input",           // Bit 21
    "Charger input",                 // Bit 22
    "Charge MOSFET on",              // Bit 23
    "Discharge MOSFET on",           // Bit 24
    "Balancing on",                  // Bit 25
    "Sleep",                         // Bit 26
    "Balancing limit",               // Bit 27
    "Balancing voltage difference",  // Bit 28
    "Automatic balancing",           // Bit 29
    "Balancing over temperature",    // Bit 30
    "Voltage protection",            // Bit 31
    "Temperature protection",        // Bit 32
    "System error",                  // Bit 33
    "DTU lost",                      // Bit 34
    "Balancing test",                // Bit 35
    "Electric heating",              // Bit 36
    "Forced output",                 // Bit 37
    "Bluetooth off",                 // Bit 38
    "Relay precharging",             // Bit 39
    "MOSFET precharging",            // Bit 40
    "Charge relay on",               // Bit 41
    "Discharge relay on",            // Bit 42
    "Crystal oscillator error",      // Bit 43
    "Forced charging",               // Bit 44
};

// Buffer size of a bitmask formatted by format_bitmask_hex(): "0x", two digits per byte and the terminator
static constexpr size_t bitmask_hex_size(size_t bytes) { return 2 + bytes * 2 + 1; }

// Formats a little-endian bitmask as "0x" followed by uppercase digits, most significant byte first. Writes into the
// caller's buffer instead of allocating a string.
template<size_t SIZE>
static const char *format_bitmask_hex(char (&buffer)[bitmask_hex_size(SIZE)], const uint8_t *data) {
  buffer[0] = '0';
  buffer[1] = 'x';
  for (size_t i = 0; i < SIZE; i++) {
    const uint8_t value = data[SIZE - 1 - i];
    buffer[2 + i * 2] = format_hex_pretty_char(value >> 4);
    buffer[3 + i * 2] = format_hex_pretty_char(value & 0x0F);
  }
  buffer[2 + SIZE * 2] = '\0';
  return buffer;
}

static std::string bitmask_to_string(const char *const messages[], uint8_t messages_size, uint64_t mask) {
  std::string values;
  for (uint8_t i = 0; i < 64; i++) {
    if ((mask & (1ULL << i)) == 0)
      continue;
    if (!values.empty())
      values.append(";");
    if (i < messages_size) {
      values.append(messages[i]);
    } else {
      char buf[16];
      snprintf(buf, sizeof(buf), "Bit %u", i);
      values.append(buf);
    }
  }
  return values;
}

static const uint16_t BATTERY_TYPE_OFFSET = 0xFAF1;
static const uint8_t BATTERY_TYPES_SIZE = 6;
static constexpr const char *const BATTERY_TYPES[BATTERY_TYPES_SIZE] = {
    "Ternary lithium",         // 0xFAF1
    "Lithium iron phosphate",  // 0xFAF2
    "Lithium titanate",        // 0xFAF3
    "Custom",                  // 0xFAF4
    "None",                    // 0xFAF5
    "Sodium-ion",              // 0xFAF6
};

struct SettingsRegister {
  uint16_t address;
  const char *name;
  float scale;
  const char *unit;
};
static const SettingsRegister SETTINGS_REGISTERS[] = {
    {0x0000, "CellOvervoltageProtection", 0.001f, "V"},
    {0x0002, "CellOvervoltageRecovery", 0.001f, "V"},
    {0x0004, "CellOvervoltageProtectionL2", 0.001f, "V"},
    {0x0006, "CellOvervoltageRecoveryL2", 0.001f, "V"},
    {0x0008, "PackOvervoltageProtection", 0.1f, "V"},
    {0x000a, "PackOvervoltageRecovery", 0.1f, "V"},
    {0x000c, "CellUndervoltageProtection", 0.001f, "V"},
    {0x000e, "CellUndervoltageRecovery", 0.001f, "V"},
    {0x0010, "CellUndervoltageProtectionL2", 0.001f, "V"},
    {0x0012, "CellUndervoltageRecoveryL2", 0.001f, "V"},
    {0x0014, "PackUndervoltageProtection", 0.1f, "V"},
    {0x0016, "PackUndervoltageRecovery", 0.1f, "V"},
    {0x0018, "CellVoltageDifferenceProtection", 0.001f, "V"},
    {0x001a, "CellVoltageDifferenceRecovery", 0.001f, "V"},
    {0x0020, "CellOvervoltageWarning", 0.001f, "V"},
    {0x0022, "CellOvervoltageWarningRecovery", 0.001f, "V"},
    {0x0024, "PackOvervoltageWarning", 0.1f, "V"},
    {0x0026, "PackOvervoltageWarningRecovery", 0.1f, "V"},
    {0x0028, "CellUndervoltageWarning", 0.001f, "V"},
    {0x002a, "CellUndervoltageWarningRecovery", 0.001f, "V"},
    {0x002c, "PackUndervoltageWarning", 0.1f, "V"},
    {0x002e, "PackUndervoltageWarningRecovery", 0.1f, "V"},
    {0x0030, "CellVoltageDifferenceWarning", 0.001f, "V"},
    {0x0032, "CellVoltageDifferenceWarningRecovery", 0.001f, "V"},
    {0x0038, "BatteryChargeOverTemperatureProtection", 1.0f, "°C"},
    {0x003a, "BatteryChargeOverTemperatureRecovery", 1.0f, "°C"},
    {0x003c, "BatteryDischargeOverTemperatureProtection", 1.0f, "°C"},
    {0x003e, "BatteryDischargeOverTemperatureRecovery", 1.0f, "°C"},
    {0x0040, "MosfetOverTemperatureProtection", 1.0f, "°C"},
    {0x0042, "MosfetOverTemperatureRecovery", 1.0f, "°C"},
    {0x0044, "BatteryChargeUnderTemperatureProtection", 1.0f, "°C"},
    {0x0046, "BatteryChargeUnderTemperatureRecovery", 1.0f, "°C"},
    {0x0048, "BatteryDischargeUnderTemperatureProtection", 1.0f, "°C"},
    {0x004a, "BatteryDischargeUnderTemperatureRecovery", 1.0f, "°C"},
    {0x004c, "BatteryChargeOverTemperatureWarning", 1.0f, "°C"},
    {0x004e, "BatteryChargeOverTemperatureWarningRecovery", 1.0f, "°C"},
    {0x0050, "BatteryDischargeOverTemperatureWarning", 1.0f, "°C"},
    {0x0052, "BatteryDischargeOverTemperatureWarningRecovery", 1.0f, "°C"},
    {0x0054, "MosfetOverTemperatureWarning", 1.0f, "°C"},
    {0x0056, "MosfetOverTemperatureWarningRecovery", 1.0f, "°C"},
    {0x0058, "BatteryChargeUnderTemperatureWarning", 1.0f, "°C"},
    {0x005a, "BatteryChargeUnderTemperatureWarningRecovery", 1.0f, "°C"},
    {0x005c, "BatteryDischargeUnderTemperatureWarning", 1.0f, "°C"},
    {0x005e, "BatteryDischargeUnderTemperatureWarningRecovery", 1.0f, "°C"},
    {0x0068, "ChargeOvercurrentProtection", 0.1f, "A"},
    {0x006a, "ChargeOvercurrentProtectionDelay", 1.0f, "s"},
    {0x006c, "DischargeOvercurrentProtection", 0.1f, "A"},
    {0x006e, "DischargeOvercurrentProtectionDelay", 1.0f, "s"},
    {0x0070, "DischargeOvercurrentProtectionL2", 0.1f, "A"},
    {0x0072, "DischargeOvercurrentProtectionDelayL2", 1.0f, "ms"},
    {0x0074, "ShortCircuitProtection", 1.0f, "A"},
    {0x0076, "ShortCircuitProtectionDelay", 1.0f, "us"},
    {0x007c, "ChargeOvercurrentWarning", 0.1f, "A"},
    {0x007e, "ChargeOvercurrentWarningRecovery", 0.1f, "A"},
    {0x0080, "DischargeOvercurrentWarning", 0.1f, "A"},
    {0x0082, "DischargeOvercurrentWarningRecovery", 0.1f, "A"},
    {0x0084, "SOCLowLevel1Warning", 1.0f, "%"},
    {0x0086, "SOCLowLevel2Warning", 1.0f, "%"},
    {0x008c, "CellBalancingVoltage", 0.001f, "V"},
    {0x008e, "CellBalancingStartVoltage", 0.001f, "V"},
    {0x0090, "CellVoltageDifferenceBalancingOn", 0.001f, "V"},
    {0x0092, "CellVoltageDifferenceBalancingOff", 0.001f, "V"},
    {0x0094, "BalancingCurrent", 1.0f, "mA"},
    {0x0096, "BalancingChargingCurrent", 0.1f, "A"},
    {0x0098, "CellType", 1.0f, ""},
    {0x009a, "CellNumber", 1.0f, "S"},
    {0x009c, "CellInternalResistanceCalibration", 0.1f, "mOhm"},
    {0x009e, "ShutdownVoltage", 0.001f, "V"},
    {0x00a0, "RequestChargeCurrent", 0.1f, "A"},
    {0x00a2, "NominalCapacity", 0.000001f, "Ah"},
    {0x00a6, "RemainingCapacity", 0.000001f, "Ah"},
    {0x00aa, "TotalCycleCapacity", 0.000001f, "Ah"},
    {0x00ae, "CellVoltageAt100PercentSoc", 0.001f, "V"},
    {0x00b0, "CellVoltageAt90PercentSoc", 0.001f, "V"},
    {0x00b2, "CellVoltageAt80PercentSoc", 0.001f, "V"},
    {0x00b4, "CellVoltageAt70PercentSoc", 0.001f, "V"},
    {0x00b6, "CellVoltageAt60PercentSoc", 0.001f, "V"},
    {0x00b8, "CellVoltageAt50PercentSoc", 0.001f, "V"},
    {0x00ba, "CellVoltageAt40PercentSoc", 0.001f, "V"},
    {0x00bc, "CellVoltageAt30PercentSoc", 0.001f, "V"},
    {0x00be, "CellVoltageAt20PercentSoc", 0.001f, "V"},
    {0x00c0, "CellVoltageAt10PercentSoc", 0.001f, "V"},
    {0x00c2, "CellVoltageAt0PercentSoc", 0.001f, "V"},
    {0x00c4, "StateOfChargeMethod", 1.0f, ""},
    {0x012a, "CurrentSensorRange", 0.1f, "A"},
    {0x012c, "NoCurrentStandbyTime", 1.0f, "s"},
    {0x0130, "StaticCurrentConsumption", 0.1f, "mA"},
    {0x0132, "TemperatureSensorMask", 1.0f, ""},
    {0x0134, "StartCurrent", 1.0f, "A"},
    {0x0136, "SystemReferenceVoltage", 0.001f, "V"},
    {0x0138, "PackVoltageConversionParameter", 1.0f, ""},
    {0x013c, "ForbidDischargeTime", 1.0f, "min"},
    {0x013e, "ForbidChargeTime", 1.0f, "min"},
    {0x0140, "AllowDischargeTime", 1.0f, "min"},
    {0x0142, "AllowChargeTime", 1.0f, "min"},
    {0x0148, "AutoShutdownTime", 1.0f, "h"},
    {0x017a, "TireLength", 1.0f, "mm"},
    {0x017c, "PulseValue", 1.0f, ""},
    {0x017e, "SecondaryModuleNum", 1.0f, ""},
};

// The temperature protection and warning thresholds (0x0038 ... 0x005E) are signed
static bool is_signed_settings_register(uint16_t address) { return address >= 0x0038 && address <= 0x005E; }

#ifdef USE_ESP32
void AntBmsBle::gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t gattc_if,
                                    esp_ble_gattc_cb_param_t *param) {
  switch (event) {
    case ESP_GATTC_OPEN_EVT: {
      break;
    }
    case ESP_GATTC_DISCONNECT_EVT: {
      this->node_state = espbt::ClientState::IDLE;

      if (this->characteristic_handle_ != 0) {
        auto status = esp_ble_gattc_unregister_for_notify(
            this->parent()->get_gattc_if(), this->parent()->get_remote_bda(), this->characteristic_handle_);
        if (status) {
          ESP_LOGW(TAG, "esp_ble_gattc_unregister_for_notify failed, status=%d", status);
        }
      }
      this->characteristic_handle_ = 0;

      this->frame_buffer_.clear();

      break;
    }
    case ESP_GATTC_SEARCH_CMPL_EVT: {
      // [esp32_ble_client:064]: [0] [16:AA:22:02:23:45] 0x00 Attempting BLE connection
      // [esp32_ble_client:126]: [0] [16:AA:22:02:23:45] ESP_GATTC_OPEN_EVT
      // [esp32_ble_client:186]: [0] [16:AA:22:02:23:45] ESP_GATTC_SEARCH_CMPL_EVT
      // [esp32_ble_client:189]: [0] [16:AA:22:02:23:45] Service UUID: 0x1800
      // [esp32_ble_client:191]: [0] [16:AA:22:02:23:45]  start_handle: 0x1  end_handle: 0x9
      // [esp32_ble_client:189]: [0] [16:AA:22:02:23:45] Service UUID: 0x1801
      // [esp32_ble_client:191]: [0] [16:AA:22:02:23:45]  start_handle: 0xa  end_handle: 0xd
      // [esp32_ble_client:189]: [0] [16:AA:22:02:23:45] Service UUID: 0xFFE0
      // [esp32_ble_client:191]: [0] [16:AA:22:02:23:45]  start_handle: 0xe  end_handle: 0xffff
      // [esp32_ble_client:193]: [0] [16:AA:22:02:23:45] Connected
      // [esp32_ble_client:069]: [0] [16:AA:22:02:23:45]  characteristic 0xFFE1, handle 0x10, properties 0x1c
      // [esp32_ble_client:069]: [0] [16:AA:22:02:23:45]  characteristic 0xFFE2, handle 0x13, properties 0xc

      auto *characteristic = this->parent_->get_characteristic(ANT_BMS_SERVICE_UUID, ANT_BMS_CHARACTERISTIC_UUID);
      if (characteristic == nullptr) {
        ESP_LOGE(TAG, "[%s] No notify service found at device, not an ANT BMS..?", this->parent_->address_str());
        break;
      }
      this->characteristic_handle_ = characteristic->handle;

      auto status = esp_ble_gattc_register_for_notify(this->parent()->get_gattc_if(), this->parent()->get_remote_bda(),
                                                      characteristic->handle);
      if (status) {
        ESP_LOGW(TAG, "esp_ble_gattc_register_for_notify failed, status=%d", status);
      }

      break;
    }
    case ESP_GATTC_REG_FOR_NOTIFY_EVT: {
      this->node_state = espbt::ClientState::ESTABLISHED;

      ESP_LOGI(TAG, "Request device info frame");
      // 0x7e 0xa1 0x02 0x6c 0x02 0x20 0x58 0xc4 0xaa 0x55
      this->send_(ANT_COMMAND_DEVICE_INFO, 0x026c, 0x20, false);

      break;
    }
    case ESP_GATTC_NOTIFY_EVT: {
      if (param->notify.handle != this->characteristic_handle_)
        break;

      char hex_buf[format_hex_pretty_size(MAX_HEX_DUMP_BYTES)];
      ESP_LOGVV(TAG, "Notification received: %s",
                format_hex_pretty_to(hex_buf, param->notify.value, param->notify.value_len, '.'));

      this->assemble(param->notify.value, param->notify.value_len);

      break;
    }
    default:
      break;
  }
}

#endif  // USE_ESP32

void AntBmsBle::assemble(const uint8_t *data, uint16_t length) {
  // ESP-IDF may pass a null value pointer for zero-length GATTC notifications.
  if (data == nullptr || length == 0)
    return;

  if (this->frame_buffer_.size() > MAX_RESPONSE_SIZE) {
    ESP_LOGW(TAG, "Maximum response size (%zu bytes) exceeded", this->frame_buffer_.size());
    this->frame_buffer_.clear();
  }

  // Flush buffer on every preamble
  if (length >= 2 && data[0] == ANT_PKT_START_1 && data[1] == ANT_PKT_START_2) {
    this->frame_buffer_.clear();
  }

  this->frame_buffer_.insert(this->frame_buffer_.end(), data, data + length);

  if (this->frame_buffer_.size() < MIN_RESPONSE_SIZE)
    return;

  const uint8_t *raw = &this->frame_buffer_[0];
  if (raw[0] != ANT_PKT_START_1 || raw[1] != ANT_PKT_START_2) {
    ESP_LOGW(TAG, "Invalid frame start, discarding");
    this->frame_buffer_.clear();
    return;
  }

  // The frame length follows from the data length and, if present, the extra section length. The end of frame
  // must not be detected by looking for 0xAA 0x55 alone: ASCII payload bytes such as the 'U' (0x55) inside the
  // software version string can end a BLE notification chunk as well (issue #172).
  uint16_t data_len = raw[5];
  uint16_t frame_len = 6 + data_len + 4;
  if (this->frame_buffer_.size() < frame_len)
    return;

  bool has_extra_section = raw[8 + data_len] == ANT_EXTRA_SECTION_START;
  if (has_extra_section) {
    if (this->frame_buffer_.size() < 12u + data_len)
      return;
    frame_len = 6 + data_len + 2 + 4 + raw[11 + data_len] + 4;
    if (this->frame_buffer_.size() < frame_len)
      return;
  }

  if (this->frame_buffer_.size() != frame_len || raw[frame_len - 2] != ANT_PKT_END_1 ||
      raw[frame_len - 1] != ANT_PKT_END_2) {
    ESP_LOGW(TAG, "Invalid frame length");
    this->frame_buffer_.clear();
    return;
  }

  uint16_t computed_crc = crc16(raw + 1, 5 + data_len);
  uint16_t remote_crc = uint16_t(raw[7 + data_len]) << 8 | (uint16_t(raw[6 + data_len]) << 0);
  if (computed_crc != remote_crc) {
    ESP_LOGW(TAG, "CRC Check failed! %04X != %04X", computed_crc, remote_crc);
    this->frame_buffer_.clear();
    return;
  }

  std::vector<uint8_t> frame(this->frame_buffer_.begin(), this->frame_buffer_.end());
  this->frame_buffer_.clear();

  if (has_extra_section) {
    uint16_t extra_computed_crc = crc16(frame.data() + 8 + data_len, frame_len - 12 - data_len);
    uint16_t extra_remote_crc = uint16_t(frame[frame_len - 3]) << 8 | (uint16_t(frame[frame_len - 4]) << 0);
    if (extra_computed_crc != extra_remote_crc) {
      ESP_LOGW(TAG, "Extra section CRC Check failed! %04X != %04X", extra_computed_crc, extra_remote_crc);
      return;
    }

    // Strip the extra section, the frame handlers expect the plain layout
    frame.erase(frame.begin() + 8 + data_len, frame.end() - 2);
  }

  this->on_ant_bms_ble_data_(frame[2], frame);
}

#ifdef USE_ESP32
void AntBmsBle::update() {
  this->track_online_status_();
  if (this->node_state != espbt::ClientState::ESTABLISHED) {
    ESP_LOGW(TAG, "[%s] Not connected", this->parent_->address_str());
    return;
  }

  // 0x7e 0xa1 0x01 0x00 0x00 0xbe 0x18 0x55 0xaa 0x55
  this->send_(ANT_COMMAND_STATUS, 0x0000, 0xbe, false);
}

#else
void AntBmsBle::update() {}
#endif  // USE_ESP32

void AntBmsBle::on_ant_bms_ble_data_(const uint8_t &function, const std::vector<uint8_t> &data) {
  this->reset_online_status_tracker_();

  switch (function) {
    case ANT_FRAME_TYPE_STATUS:
      this->on_status_data_(data);
      break;
    case ANT_FRAME_TYPE_DEVICE_INFO: {
      if (data.size() < 5)
        break;
      uint16_t addr = data[3] | (uint16_t(data[4]) << 8);
      if (addr == 0x026c) {
        this->on_device_info_data_(data);
      } else {
        this->on_settings_data_(data);
      }
      break;
    }
    case ANT_FRAME_TYPE_AUTHENTICATION:
      this->on_authentication_data_(data);
      break;
    case ANT_FRAME_TYPE_WRITE_REGISTER_ACK:
      this->on_write_register_ack_data_(data);
      break;
    default:
      char hex_buf[format_hex_pretty_size(MAX_HEX_DUMP_BYTES)];
      ESP_LOGW(TAG, "Unhandled response received (function 0x%02X): %s", function,
               format_hex_pretty_to(hex_buf, data, '.'));
  }
}

void AntBmsBle::on_status_data_(const std::vector<uint8_t> &data) {
  const uint32_t now = millis();
  if (this->throttle_ > 0 && now - this->last_status_data_ < this->throttle_) {
    return;
  }
  this->last_status_data_ = now;

  auto ant_get_16bit = [&](size_t i) -> uint16_t {
    return (uint16_t(data[i + 1]) << 8) | (uint16_t(data[i + 0]) << 0);
  };
  auto ant_get_32bit = [&](size_t i) -> uint32_t {
    return (uint32_t(ant_get_16bit(i + 2)) << 16) | (uint32_t(ant_get_16bit(i + 0)) << 0);
  };

  ESP_LOGI(TAG, "Status frame (%zu bytes):", data.size());
  log_hex_chunked(TAG, data.data(), data.size());

  if (data.size() < 6 || data.size() != (6 + data[5] + 4)) {
    ESP_LOGW(TAG, "Skipping status frame because of invalid length");
    return;
  }

  if (data[8] > 4 || data[9] > 32 || data.size() < 112 + 2 * (size_t(data[8]) + data[9])) {
    ESP_LOGW(TAG, "Skipping status frame because of invalid cell (%d) or temperature sensor (%d) count", data[9],
             data[8]);
    return;
  }

  // Status request
  // -> 0x7e 0xa1 0x01 0x00 0x00 0xbe 0x18 0x55 0xaa 0x55
  //
  // Status response
  //
  // Byte Len Payload     Description                      Unit  Precision
  //   0   2  0x7E 0xA1   Start of frame
  //   2   1  0x11        Function
  //   3   2  0x00 0x00   Address
  //   5   1  0x8E        Data length
  //   6   1  0x05        Permissions
  ESP_LOGI(TAG, "  Permissions: %d", data[6]);

  //   7   1  0x01        Battery status (0: Unknown, 1: Idle, 2: Charge, 3: Discharge, 4: Standby, 5: Error)
  uint8_t raw_battery_status = data[7];
  this->publish_state_(this->battery_status_code_sensor_, (float) raw_battery_status);
  if (raw_battery_status < BATTERY_STATUS_SIZE) {
    this->publish_state_(this->battery_status_text_sensor_, BATTERY_STATUS[raw_battery_status]);
  } else {
    this->publish_state_(this->battery_status_text_sensor_, "Unknown");
  }

  //   8   1  0x04        Number of temperature sensors       max 4.
  uint8_t temperature_sensors = data[8];
  ESP_LOGI(TAG, "  Number of temperature sensors: %d", temperature_sensors);

  //   9   1  0x0E        Number of cells (14)                max 32
  uint8_t cells = data[9];
  this->publish_state_(this->battery_strings_sensor_, cells * 1.0f);

  //  10   8  0x02 0x00 0x00 0x00 0x00 0x00 0x00 0x00   Protection bitmask
  uint64_t protection_bitmask = (uint64_t(ant_get_32bit(14)) << 32) | ant_get_32bit(10);
  this->publish_state_(this->protections_text_sensor_,
                       bitmask_to_string(PROTECTIONS, PROTECTIONS_SIZE, protection_bitmask));
  char protections_hex[bitmask_hex_size(8)];
  this->publish_state_(this->protections_bitmask_hex_text_sensor_,
                       format_bitmask_hex<8>(protections_hex, data.data() + 10));

  //  18   8  0x00 0x00 0x00 0x01 0x00 0x00 0x00 0x00   Warning bitmask
  uint64_t warning_bitmask = (uint64_t(ant_get_32bit(22)) << 32) | ant_get_32bit(18);
  this->publish_state_(this->warnings_text_sensor_, bitmask_to_string(WARNINGS, WARNINGS_SIZE, warning_bitmask));
  char warnings_hex[bitmask_hex_size(8)];
  this->publish_state_(this->warnings_bitmask_hex_text_sensor_, format_bitmask_hex<8>(warnings_hex, data.data() + 18));

  //  26   8  0x00 0x00 0x00 0x00 0x00 0x00 0x00 0x00   Balancing? bitmask

  //  34   2  0x11 0x10   Cell voltage 1             uint16_t
  //  36   2  0x11 0x10   Cell voltage 2
  //  38   2  0x11 0x10   Cell voltage 3
  //  40   2  0x11 0x10   Cell voltage 4
  //  42   2  0x11 0x10   Cell voltage 5
  //  44   2  0x11 0x10   Cell voltage 6
  //  46   2  0x11 0x10   Cell voltage 7
  //  48   2  0x11 0x10   Cell voltage 8
  //  50   2  0x11 0x10   Cell voltage 9
  //  52   2  0x11 0x10   Cell voltage 10
  //  54   2  0x11 0x10   Cell voltage 11
  //  56   2  0x11 0x10   Cell voltage 12
  //  58   2  0x11 0x10   Cell voltage 13
  //  60   2  0x11 0x10   Cell voltage 14            uint16_t
  for (uint8_t i = 0; i < cells; i++) {
    this->publish_state_(this->cells_[i].cell_voltage_sensor_, ant_get_16bit(i * 2 + 34) * 0.001f);
  }

  uint8_t offset = cells * 2;

  //  62   2  0x1C 0x00   Temperature sensor 1        int16_t
  //  64   2  0x1C 0x00   Temperature sensor 2        int16_t
  //  66   2  0xD8 0xFF   Temperature sensor 3        int16_t
  //  68   2  0x1C 0x00   Temperature sensor 4        int16_t
  //  70   2  0x1C 0x00   Mosfet temperature          int16_t
  //  72   2  0x1C 0x00   Balancer temperature        int16_t
  for (uint8_t i = 0; i < temperature_sensors; i++) {
    this->publish_state_(this->temperatures_[i].temperature_sensor_,
                         ((int16_t) ant_get_16bit(i * 2 + 34 + offset)) * 1.0f);
  }

  offset = offset + (temperature_sensors * 2);

  //  70   2  0x1C 0x00   Mosfet temperature          int16_t
  this->publish_state_(this->temperatures_[temperature_sensors].temperature_sensor_,
                       ((int16_t) ant_get_16bit(34 + offset)) * 1.0f);

  //  72   2  0x1C 0x00   Balancer temperature        int16_t
  this->publish_state_(this->temperatures_[temperature_sensors + 1].temperature_sensor_,
                       ((int16_t) ant_get_16bit(36 + offset)) * 1.0f);

  //  74   2  0x7E 0x16   Total voltage              uint16_t
  this->publish_state_(this->total_voltage_sensor_, ant_get_16bit(38 + offset) * 0.01f);

  //  76   2  0x00 0x00   Current                     int16_t
  this->publish_state_(this->current_sensor_, ((int16_t) ant_get_16bit(40 + offset)) * 0.1f);

  //  78   2  0x60 0x00   State of charge            uint16_t
  this->publish_state_(this->soc_sensor_, ((int16_t) ant_get_16bit(42 + offset)) * 1.0f);

  //  80   2  0x64 0x00   State of health            uint16_t
  this->publish_state_(this->state_of_health_sensor_, ant_get_16bit(44 + offset) * 1.0f);

  //  82   1  0x01        Discharge MOS status
  uint8_t raw_discharge_mosfet_status = data[46 + offset];
  this->publish_state_(this->discharge_mosfet_status_code_sensor_, (float) raw_discharge_mosfet_status);
  if (raw_discharge_mosfet_status < DISCHARGE_MOSFET_STATUS_SIZE) {
    this->publish_state_(this->discharge_mosfet_status_text_sensor_,
                         DISCHARGE_MOSFET_STATUS[raw_discharge_mosfet_status]);
  } else {
    this->publish_state_(this->discharge_mosfet_status_text_sensor_, "Unknown");
  }
  this->publish_state_(this->discharging_switch_, (bool) (raw_discharge_mosfet_status == 0x01));

  //  83   1  0x01        Charge MOS status
  uint8_t raw_charge_mosfet_status = data[47 + offset];
  this->publish_state_(this->charge_mosfet_status_code_sensor_, (float) raw_charge_mosfet_status);
  if (raw_charge_mosfet_status < CHARGE_MOSFET_STATUS_SIZE) {
    this->publish_state_(this->charge_mosfet_status_text_sensor_, CHARGE_MOSFET_STATUS[raw_charge_mosfet_status]);
  } else {
    this->publish_state_(this->charge_mosfet_status_text_sensor_, "Unknown");
  }
  this->publish_state_(this->charging_switch_, (bool) (raw_charge_mosfet_status == 0x01));

  //  84   1  0x00        Balancer status
  uint8_t raw_balancer_status = data[48 + offset];
  this->publish_state_(this->balancer_status_code_sensor_, (float) raw_balancer_status);
  this->publish_state_(this->balancer_switch_, (bool) (raw_balancer_status == 0x04));
  if (raw_balancer_status < BALANCER_STATUS_SIZE) {
    this->publish_state_(this->balancer_status_text_sensor_, BALANCER_STATUS[raw_balancer_status]);
  } else {
    this->publish_state_(this->balancer_status_text_sensor_, "Unknown");
  }

  //  85   1  0x00        Reserved
  //  86   4  0x80 0xC3 0xC9 0x01    Battery capacity            uint32_t
  this->publish_state_(this->total_battery_capacity_setting_sensor_, ant_get_32bit(50 + offset) * 0.000001f);

  //  90   4  0x4F 0x55 0xB3 0x01    Battery capacity remaining  uint32_t
  this->publish_state_(this->capacity_remaining_sensor_, ant_get_32bit(54 + offset) * 0.000001f);

  //  94   4  0x08 0x53 0x00 0x00    Total battery cycles capacity     uint32_t
  this->publish_state_(this->battery_cycle_capacity_sensor_, ant_get_32bit(58 + offset) * 0.001f);

  //  98   4  0x00 0x00 0x00 0x00    Power
  this->publish_state_(this->power_sensor_, ((int32_t) ant_get_32bit(62 + offset)) * 1.0f);

  // 102   4  0x6B 0x28 0x12 0x00    Total runtime
  uint32_t raw_total_runtime = ant_get_32bit(66 + offset);
  this->publish_state_(this->total_runtime_sensor_, (float) raw_total_runtime);
  this->publish_state_(this->total_runtime_formatted_text_sensor_, format_total_runtime_(raw_total_runtime));

  // 106   4  0x00 0x00 0x00 0x00    Balanced cell bitmask
  this->publish_state_(this->balanced_cell_bitmask_sensor_, (float) ant_get_32bit(70 + offset));

  // 110   2  0x11 0x10              Maximum cell voltage
  this->publish_state_(this->max_cell_voltage_sensor_, ant_get_16bit(74 + offset) * 0.001f);

  // 112   2  0x01 0x00              Maximum voltage cell
  this->publish_state_(this->max_voltage_cell_sensor_, ant_get_16bit(76 + offset) * 1.0f);

  // 114   2  0x11 0x10              Minimum cell voltage
  this->publish_state_(this->min_cell_voltage_sensor_, ant_get_16bit(78 + offset) * 0.001f);

  // 116   2  0x01 0x00              Minimum voltage cell
  this->publish_state_(this->min_voltage_cell_sensor_, ant_get_16bit(80 + offset) * 1.0f);

  // 118   2  0x00 0x00              Delta cell voltage
  this->publish_state_(this->delta_cell_voltage_sensor_, ant_get_16bit(82 + offset) * 0.001f);

  // 120   2  0x11 0x10              Average cell voltage
  this->publish_state_(this->average_cell_voltage_sensor_, ant_get_16bit(84 + offset) * 0.001f);

  // 122   2  0x02 0x00              Discharge MOSFET, voltage between D-S             V     0.1
  this->publish_state_(this->mosfet_ds_voltage_sensor_, ant_get_16bit(86 + offset) * 0.1f);

  // 124   2  0x70 0x00              Drive voltage (discharge MOSFET)                  V     0.1
  this->publish_state_(this->discharge_mosfet_drive_voltage_sensor_, ant_get_16bit(88 + offset) * 0.1f);

  // 126   2  0x03 0x00              Drive voltage (charge MOSFET)                     V     0.1
  this->publish_state_(this->charge_mosfet_drive_voltage_sensor_, ant_get_16bit(90 + offset) * 0.1f);

  // 128   2  0xAC 0x02              F40com (comparator initial value at zero current)

  // 130   2  0xF1 0xFA              Battery type (0xFAF1: Ternary lithium, 0xFAF2: Lithium iron phosphate,
  //                                               0xFAF3: Lithium titanate, 0xFAF4: Custom, 0xFAF5: None,
  //                                               0xFAF6: Sodium-ion)
  uint16_t raw_battery_type = ant_get_16bit(94 + offset);
  if (raw_battery_type >= BATTERY_TYPE_OFFSET && raw_battery_type - BATTERY_TYPE_OFFSET < BATTERY_TYPES_SIZE) {
    this->publish_state_(this->battery_type_text_sensor_, BATTERY_TYPES[raw_battery_type - BATTERY_TYPE_OFFSET]);
  } else {
    this->publish_state_(this->battery_type_text_sensor_, "Unknown");
  }

  // 132   4  0x7D 0x2E 0x00 0x00    Total discharging capacity
  this->publish_state_(this->total_discharging_capacity_sensor_, ant_get_32bit(96 + offset) * 0.001f);

  // 136   4  0x94 0x77 0x00 0x00    Total charging capacity
  this->publish_state_(this->total_charging_capacity_sensor_, ant_get_32bit(100 + offset) * 0.001f);

  // 140   4  0xDE 0x07 0x00 0x00    Total discharging time
  uint32_t raw_total_discharging_time = ant_get_32bit(104 + offset);
  this->publish_state_(this->total_discharging_time_sensor_, (float) raw_total_discharging_time);
  this->publish_state_(this->total_discharging_time_formatted_text_sensor_,
                       format_total_runtime_(raw_total_discharging_time));

  // 144   4  0x77 0x76 0x00 0x00    Total charging time
  uint32_t raw_total_charging_time = ant_get_32bit(108 + offset);
  this->publish_state_(this->total_charging_time_sensor_, (float) raw_total_charging_time);
  this->publish_state_(this->total_charging_time_formatted_text_sensor_,
                       format_total_runtime_(raw_total_charging_time));

  // Newer firmware versions append four more fields. The remaining times are computed by the BMS.
  if (data[5] < 118 + offset) {
    return;
  }

  // 152   4  0x00 0x00 0x00 0x00    Charging time (newChTime, unknown meaning)               s
  // 156   4  0x00 0x00 0x00 0x00    Charging time interval (chTimeInterval, unknown meaning) s
  // 160   2  0x00 0x00              Remaining charging time                                  min
  this->publish_state_(this->remaining_charging_time_sensor_, ant_get_16bit(120 + offset) * 1.0f);

  // 162   2  0x00 0x00              Remaining discharging time                               min
  this->publish_state_(this->remaining_discharging_time_sensor_, ant_get_16bit(122 + offset) * 1.0f);
}

void AntBmsBle::on_device_info_data_(const std::vector<uint8_t> &data) {
  ESP_LOGI(TAG, "Device info frame (%zu bytes):", data.size());
  log_hex_chunked(TAG, data.data(), data.size());

  // The hardware version (16 bytes) and software version (16 bytes) span bytes
  // 6...37, so a shorter frame would read past the buffer.
  if (data.size() < 38) {
    ESP_LOGW(TAG, "Skipping device info frame because of invalid length");
    return;
  }

  // Status request
  // -> 0x7e 0xa1 0x02 0x6c 0x02 0x20 0x58 0xc4 0xaa 0x55
  //
  // Device info response
  //
  // Byte Len Payload     Description                      Unit  Precision
  //   0   2  0x7E 0xA1   Start of frame
  //   2   1  0x12        Function
  //   3   2  0x6C 0x02   Address
  //   5   1  0x20        Data length (32 bytes!)
  //   6  16  0x31 0x36 0x5A 0x4D 0x00 0x00 0x00 0x00 0x00 0x00 0x00 0x00 0x00 0x00 0x00 0x00    Hardware version
  auto device_model_begin = data.begin() + 6;
  this->publish_state_(this->device_model_text_sensor_,
                       std::string(device_model_begin, std::find(device_model_begin, data.begin() + 6 + 16, '\0')));

  //  22  16  0x31 0x36 0x5A 0x4D 0x55 0x42 0x30 0x30 0x2D 0x32 0x31 0x31 0x30 0x32 0x36 0x41    Software version
  auto software_version_begin = data.begin() + 22;
  this->publish_state_(
      this->software_version_text_sensor_,
      std::string(software_version_begin, std::find(software_version_begin, data.begin() + 22 + 16, '\0')));

  //  38   2  0x72 0x08   CRC
  //  40   1  0xFF        Reserved
  //  41   1  0x0B        Reserved
  //  42   1  0x00        Reserved
  //  43   1  0x00        Reserved
  //  44   2  0x41 0xF2   CRC unused
  //  46   2  0xAA 0x55   End of frame
}

void AntBmsBle::on_authentication_data_(const std::vector<uint8_t> &data) {
  // 0x7E 0xA1 0x43 0x6A 0x01 0x02 0x05 0x00 0x1E 0x5C 0xAA 0x55
  //  0    1    2    3    4    5    6    7    8    9    10   11
  // head add  func addr addr len  permission crc crc  end  end
  if (data.size() < 12 || data[5] < 2) {
    ESP_LOGW(TAG, "Skipping authentication response because of invalid length");
    return;
  }

  ESP_LOGD(TAG, "Authentication response: permission level %u", (unsigned) (data[6] | (uint16_t(data[7]) << 8)));
}

void AntBmsBle::on_write_register_ack_data_(const std::vector<uint8_t> &data) {
  // 0x7E 0xA1 0x61 0x04 0x00 0x02 0x01 0x00 0xF2 0x2B 0xAA 0x55    Register 0x04 ACK
  //  0    1    2    3    4    5    6    7    8    9    10   11
  // head add  func addr addr len  result    crc  crc  end  end
  if (data.size() < 12 || data[5] < 2) {
    ESP_LOGW(TAG, "Skipping write register acknowledgement because of invalid length");
    return;
  }

  ESP_LOGD(TAG, "Write register 0x%04X acknowledged: %u", (unsigned) (data[3] | (uint16_t(data[4]) << 8)),
           (unsigned) (data[6] | (uint16_t(data[7]) << 8)));
}

void AntBmsBle::on_settings_data_(const std::vector<uint8_t> &data) {
  auto ant_get_16bit = [&](size_t i) -> uint16_t {
    return (uint16_t(data[i + 1]) << 8) | (uint16_t(data[i + 0]) << 0);
  };
  auto ant_get_32bit = [&](size_t i) -> uint32_t {
    return (uint32_t(ant_get_16bit(i + 2)) << 16) | (uint32_t(ant_get_16bit(i + 0)) << 0);
  };

  uint16_t address = ant_get_16bit(3);
  uint8_t data_len = data[5];

  for (const auto &p : SETTINGS_REGISTERS) {
    if (p.address != address)
      continue;
    uint32_t raw = data_len == 4 ? ant_get_32bit(6) : ant_get_16bit(6);
    if (raw == (data_len == 4 ? 0xFFFFFFFF : 0xFFFF)) {
      ESP_LOGI(TAG, "  %s: not configured", p.name);
      return;
    }
    float value = (is_signed_settings_register(address) && data_len != 4) ? (int16_t) raw * p.scale : raw * p.scale;
    ESP_LOGI(TAG, "  %s: %.3f %s", p.name, value, p.unit);
    return;
  }
  ESP_LOGW(TAG, "Unknown settings address: 0x%04X", address);
}

void AntBmsBle::track_online_status_() {
  if (this->no_response_count_ < MAX_NO_RESPONSE_COUNT) {
    this->no_response_count_++;
  }
  if (this->no_response_count_ == MAX_NO_RESPONSE_COUNT) {
    this->publish_device_unavailable_();
    this->no_response_count_++;
  }
}

void AntBmsBle::reset_online_status_tracker_() {
  this->no_response_count_ = 0;
  this->publish_state_(this->online_status_binary_sensor_, true);
}

void AntBmsBle::publish_device_unavailable_() {
  this->publish_state_(this->online_status_binary_sensor_, false);
  this->publish_state_(this->discharge_mosfet_status_text_sensor_, "Offline");
  this->publish_state_(this->charge_mosfet_status_text_sensor_, "Offline");
  this->publish_state_(this->balancer_status_text_sensor_, "Offline");
  this->publish_state_(this->total_runtime_formatted_text_sensor_, "Offline");
  this->publish_state_(this->battery_status_text_sensor_, "Offline");
  this->publish_state_(this->total_discharging_time_formatted_text_sensor_, "Offline");
  this->publish_state_(this->total_charging_time_formatted_text_sensor_, "Offline");
  this->publish_state_(this->protections_text_sensor_, "Offline");
  this->publish_state_(this->warnings_text_sensor_, "Offline");
  this->publish_state_(this->protections_bitmask_hex_text_sensor_, "Offline");
  this->publish_state_(this->warnings_bitmask_hex_text_sensor_, "Offline");
  this->publish_state_(this->battery_type_text_sensor_, "Offline");

  this->publish_state_(battery_strings_sensor_, NAN);
  this->publish_state_(current_sensor_, NAN);
  this->publish_state_(soc_sensor_, NAN);
  this->publish_state_(total_battery_capacity_setting_sensor_, NAN);
  this->publish_state_(capacity_remaining_sensor_, NAN);
  this->publish_state_(battery_cycle_capacity_sensor_, NAN);
  this->publish_state_(total_voltage_sensor_, NAN);
  this->publish_state_(total_runtime_sensor_, NAN);
  this->publish_state_(average_cell_voltage_sensor_, NAN);
  this->publish_state_(power_sensor_, NAN);
  this->publish_state_(min_cell_voltage_sensor_, NAN);
  this->publish_state_(max_cell_voltage_sensor_, NAN);
  this->publish_state_(min_voltage_cell_sensor_, NAN);
  this->publish_state_(max_voltage_cell_sensor_, NAN);
  this->publish_state_(charge_mosfet_status_code_sensor_, NAN);
  this->publish_state_(discharge_mosfet_status_code_sensor_, NAN);
  this->publish_state_(balancer_status_code_sensor_, NAN);
  this->publish_state_(state_of_health_sensor_, NAN);
  this->publish_state_(battery_status_code_sensor_, NAN);
  this->publish_state_(total_discharging_capacity_sensor_, NAN);
  this->publish_state_(total_charging_capacity_sensor_, NAN);
  this->publish_state_(total_discharging_time_sensor_, NAN);
  this->publish_state_(total_charging_time_sensor_, NAN);
  this->publish_state_(balanced_cell_bitmask_sensor_, NAN);
  this->publish_state_(remaining_charging_time_sensor_, NAN);
  this->publish_state_(remaining_discharging_time_sensor_, NAN);
  this->publish_state_(mosfet_ds_voltage_sensor_, NAN);
  this->publish_state_(discharge_mosfet_drive_voltage_sensor_, NAN);
  this->publish_state_(charge_mosfet_drive_voltage_sensor_, NAN);

  for (auto &temperature : this->temperatures_) {
    this->publish_state_(temperature.temperature_sensor_, NAN);
  }

  for (auto &cell : this->cells_) {
    this->publish_state_(cell.cell_voltage_sensor_, NAN);
  }
}

void AntBmsBle::dump_config() {  // NOLINT(google-readability-function-size,readability-function-size)
  ESP_LOGCONFIG(TAG, "AntBmsBle:");

  LOG_SENSOR("", "Battery Strings", this->battery_strings_sensor_);
  LOG_SENSOR("", "Total Voltage", this->total_voltage_sensor_);
  LOG_SENSOR("", "Total Runtime", this->total_runtime_sensor_);
  LOG_SENSOR("", "Current", this->current_sensor_);
  LOG_SENSOR("", "SoC", this->soc_sensor_);
  LOG_SENSOR("", "Total Battery Capacity Setting", this->total_battery_capacity_setting_sensor_);
  LOG_SENSOR("", "Capacity Remaining", this->capacity_remaining_sensor_);
  LOG_SENSOR("", "Battery Cycle Capacity", this->battery_cycle_capacity_sensor_);
  LOG_SENSOR("", "Average cell voltage sensor", this->average_cell_voltage_sensor_);
  LOG_SENSOR("", "Power", this->power_sensor_);
  LOG_SENSOR("", "Minimum cell voltage", this->min_cell_voltage_sensor_);
  LOG_SENSOR("", "Maximum cell voltage", this->max_cell_voltage_sensor_);
  LOG_SENSOR("", "Min Voltage Cell", this->min_voltage_cell_sensor_);
  LOG_SENSOR("", "Max Voltage Cell", this->max_voltage_cell_sensor_);
  LOG_SENSOR("", "Delta Cell Voltage", this->delta_cell_voltage_sensor_);
  LOG_SENSOR("", "Temperature 1", this->temperatures_[0].temperature_sensor_);
  LOG_SENSOR("", "Temperature 2", this->temperatures_[1].temperature_sensor_);
  LOG_SENSOR("", "Temperature 3", this->temperatures_[2].temperature_sensor_);
  LOG_SENSOR("", "Temperature 4", this->temperatures_[3].temperature_sensor_);
  LOG_SENSOR("", "Temperature 5", this->temperatures_[4].temperature_sensor_);
  LOG_SENSOR("", "Temperature 6", this->temperatures_[5].temperature_sensor_);
  LOG_SENSOR("", "Cell Voltage 1", this->cells_[0].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 2", this->cells_[1].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 3", this->cells_[2].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 4", this->cells_[3].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 5", this->cells_[4].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 6", this->cells_[5].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 7", this->cells_[6].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 8", this->cells_[7].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 9", this->cells_[8].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 10", this->cells_[9].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 11", this->cells_[10].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 12", this->cells_[11].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 13", this->cells_[12].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 14", this->cells_[13].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 15", this->cells_[14].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 16", this->cells_[15].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 17", this->cells_[16].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 18", this->cells_[17].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 19", this->cells_[18].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 20", this->cells_[19].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 21", this->cells_[20].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 22", this->cells_[21].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 23", this->cells_[22].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 24", this->cells_[23].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 25", this->cells_[24].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 26", this->cells_[25].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 27", this->cells_[26].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 28", this->cells_[27].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 29", this->cells_[28].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 30", this->cells_[29].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 31", this->cells_[30].cell_voltage_sensor_);
  LOG_SENSOR("", "Cell Voltage 32", this->cells_[31].cell_voltage_sensor_);
  LOG_SENSOR("", "Charge Mosfet Status Code", this->charge_mosfet_status_code_sensor_);
  LOG_SENSOR("", "Discharge Mosfet Status Code", this->discharge_mosfet_status_code_sensor_);
  LOG_SENSOR("", "Balancer Status Code", this->balancer_status_code_sensor_);
  LOG_SENSOR("", "State Of Health", this->state_of_health_sensor_);
  LOG_SENSOR("", "Battery Status Code", this->battery_status_code_sensor_);
  LOG_SENSOR("", "Total Discharging Capacity", this->total_discharging_capacity_sensor_);
  LOG_SENSOR("", "Total Charging Capacity", this->total_charging_capacity_sensor_);
  LOG_SENSOR("", "Total Discharging Time", this->total_discharging_time_sensor_);
  LOG_SENSOR("", "Total Charging Time", this->total_charging_time_sensor_);
  LOG_SENSOR("", "Balanced Cell Bitmask", this->balanced_cell_bitmask_sensor_);
  LOG_SENSOR("", "Remaining Charging Time", this->remaining_charging_time_sensor_);
  LOG_SENSOR("", "Remaining Discharging Time", this->remaining_discharging_time_sensor_);
  LOG_SENSOR("", "MOSFET D-S Voltage", this->mosfet_ds_voltage_sensor_);
  LOG_SENSOR("", "Discharge MOSFET Drive Voltage", this->discharge_mosfet_drive_voltage_sensor_);
  LOG_SENSOR("", "Charge MOSFET Drive Voltage", this->charge_mosfet_drive_voltage_sensor_);

  LOG_TEXT_SENSOR("", "Discharge Mosfet Status", this->discharge_mosfet_status_text_sensor_);
  LOG_TEXT_SENSOR("", "Charge Mosfet Status", this->charge_mosfet_status_text_sensor_);
  LOG_TEXT_SENSOR("", "Balancer Status", this->balancer_status_text_sensor_);
  LOG_TEXT_SENSOR("", "Total Runtime Formatted", this->total_runtime_formatted_text_sensor_);
  LOG_TEXT_SENSOR("", "Battery Status", this->battery_status_text_sensor_);
  LOG_TEXT_SENSOR("", "Total Discharging Time Formatted", this->total_discharging_time_formatted_text_sensor_);
  LOG_TEXT_SENSOR("", "Total Charging Time Formatted", this->total_charging_time_formatted_text_sensor_);
  LOG_TEXT_SENSOR("", "Device Model", this->device_model_text_sensor_);
  LOG_TEXT_SENSOR("", "Software Version", this->software_version_text_sensor_);
  LOG_TEXT_SENSOR("", "Protections", this->protections_text_sensor_);
  LOG_TEXT_SENSOR("", "Warnings", this->warnings_text_sensor_);
  LOG_TEXT_SENSOR("", "Protections Bitmask Hex", this->protections_bitmask_hex_text_sensor_);
  LOG_TEXT_SENSOR("", "Warnings Bitmask Hex", this->warnings_bitmask_hex_text_sensor_);
  LOG_TEXT_SENSOR("", "Battery Type", this->battery_type_text_sensor_);

  LOG_SWITCH("", "Charging", this->charging_switch_);
  LOG_SWITCH("", "Discharging", this->discharging_switch_);
  LOG_SWITCH("", "Balancer", this->balancer_switch_);
  LOG_SWITCH("", "Buzzer", this->buzzer_switch_);
}

void AntBmsBle::publish_state_(binary_sensor::BinarySensor *binary_sensor, const bool &state) {
  if (binary_sensor == nullptr)
    return;

  binary_sensor->publish_state(state);
}

void AntBmsBle::publish_state_(sensor::Sensor *sensor, float value) {
  if (sensor == nullptr)
    return;

  sensor->publish_state(value);
}

void AntBmsBle::publish_state_(switch_::Switch *obj, const bool &state) {
  if (obj == nullptr)
    return;

  obj->publish_state(state);
}

void AntBmsBle::publish_state_(text_sensor::TextSensor *text_sensor, const std::string &state) {
  if (text_sensor == nullptr)
    return;

  text_sensor->publish_state(state);
}

std::array<uint8_t, 10> AntBmsBle::build_frame(uint8_t function, uint16_t address, uint8_t value) {
  std::array<uint8_t, 10> frame{};
  frame[0] = 0x7e;
  frame[1] = 0xa1;
  frame[2] = function;
  frame[3] = address >> 0;
  frame[4] = address >> 8;
  frame[5] = value;
  auto crc = crc16(frame.data() + 1, 5);
  frame[6] = crc >> 0;
  frame[7] = crc >> 8;
  frame[8] = 0xaa;
  frame[9] = 0x55;
  return frame;
}

#ifdef USE_ESP32
void AntBmsBle::write_register(uint16_t address, uint8_t value) {
  this->send_(ANT_COMMAND_WRITE_REGISTER, address, value, true);
}

void AntBmsBle::read_settings(uint16_t address) {
  static const uint16_t UINT32_ADDRESSES[] = {0x00a2, 0x00a6, 0x00aa};
  uint8_t data_len = 0x02;
  for (auto a : UINT32_ADDRESSES) {
    if (a == address) {
      data_len = 0x04;
      break;
    }
  }
  this->send_(ANT_COMMAND_DEVICE_INFO, address, data_len, false);
}

bool AntBmsBle::authenticate_() {
  uint8_t frame[22];

  frame[0] = 0x7e;   // header
  frame[1] = 0xa1;   // header
  frame[2] = 0x23;   // control
  frame[3] = 0x6a;   // address
  frame[4] = 0x01;   // address
  frame[5] = 0x0c;   // data len
  frame[6] = 0x31;   // 1
  frame[7] = 0x32;   // 2
  frame[8] = 0x33;   // 3
  frame[9] = 0x34;   // 4
  frame[10] = 0x35;  // 5
  frame[11] = 0x36;  // 6
  frame[12] = 0x37;  // 7
  frame[13] = 0x38;  // 8
  frame[14] = 0x39;  // 9
  frame[15] = 0x61;  // a
  frame[16] = 0x62;  // b
  frame[17] = 0x63;  // c

  auto crc = crc16(frame + 1, 17);
  frame[18] = crc >> 0;  // CRC
  frame[19] = crc >> 8;  // CRC

  frame[20] = 0xaa;
  frame[21] = 0x55;

  char hex_buf[format_hex_pretty_size(MAX_HEX_DUMP_BYTES)];
  ESP_LOGVV(TAG, "Send command: %s", format_hex_pretty_to(hex_buf, frame, sizeof(frame), '.'));
  auto status = esp_ble_gattc_write_char(this->parent_->get_gattc_if(), this->parent_->get_conn_id(),
                                         this->characteristic_handle_, sizeof(frame), frame, ESP_GATT_WRITE_TYPE_NO_RSP,
                                         ESP_GATT_AUTH_REQ_NONE);

  if (status) {
    ESP_LOGW(TAG, "[%s] esp_ble_gattc_write_char failed, status=%d", this->parent_->address_str(), status);
  }

  return (status == 0);
}

bool AntBmsBle::authenticate_variable_(const uint8_t *data, uint8_t data_len) {
  std::vector<uint8_t> frame = {0x7E, 0xA1, 0x23, 0x6A, 0x01};
  frame.push_back(data_len);
  for (int i = 0; i < data_len; i++) {
    frame.push_back(data[i]);
  }
  auto crc = crc16(frame.data() + 1, frame.size());
  frame.push_back(crc >> 0);
  frame.push_back(crc >> 8);
  frame.push_back(0xAA);
  frame.push_back(0x55);

  char hex_buf[format_hex_pretty_size(MAX_HEX_DUMP_BYTES)];
  ESP_LOGVV(TAG, "Send command: %s", format_hex_pretty_to(hex_buf, frame, '.'));
  auto status = esp_ble_gattc_write_char(this->parent_->get_gattc_if(), this->parent_->get_conn_id(),
                                         this->characteristic_handle_, frame.size(), &frame.front(),
                                         ESP_GATT_WRITE_TYPE_NO_RSP, ESP_GATT_AUTH_REQ_NONE);

  if (status) {
    ESP_LOGW(TAG, "[%s] esp_ble_gattc_write_char failed, status=%d", this->parent_->address_str(), status);
  }

  return (status == 0);
}

bool AntBmsBle::send_(uint8_t function, uint16_t address, uint8_t value, bool authenticate) {
  if (authenticate) {
    this->authenticate_();
  }

  auto frame = build_frame(function, address, value);

  char hex_buf[format_hex_pretty_size(MAX_HEX_DUMP_BYTES)];
  ESP_LOGVV(TAG, "Send command: %s", format_hex_pretty_to(hex_buf, frame, '.'));
  auto status = esp_ble_gattc_write_char(this->parent_->get_gattc_if(), this->parent_->get_conn_id(),
                                         this->characteristic_handle_, frame.size(), frame.data(),
                                         ESP_GATT_WRITE_TYPE_NO_RSP, ESP_GATT_AUTH_REQ_NONE);

  if (status) {
    ESP_LOGW(TAG, "[%s] esp_ble_gattc_write_char failed, status=%d", this->parent_->address_str(), status);
  }

  return (status == 0);
}

#endif  // USE_ESP32

}  // namespace esphome::ant_bms_ble
