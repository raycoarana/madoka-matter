#include "madoka/controller.hpp"

#include <chrono>
#include <cmath>
#include <limits>

namespace madoka {
namespace {
constexpr uint8_t kPowerValue = 0x20;
constexpr uint8_t kModeValue = 0x20;
constexpr uint8_t kCoolingSetpoint = 0x20;
constexpr uint8_t kHeatingSetpoint = 0x21;
constexpr uint8_t kCoolingLowerLimit = 0xa2;
constexpr uint8_t kHeatingLowerLimit = 0xa3;
constexpr uint8_t kCoolingUpperLimit = 0xb2;
constexpr uint8_t kHeatingUpperLimit = 0xb3;
constexpr uint8_t kIndoorTemperature = 0x40;
constexpr uint8_t kOutdoorTemperature = 0x41;
constexpr double kGfloatStep = 1.0 / 128.0;

const std::vector<uint8_t>& required(const Response& response, uint8_t id, size_t size) {
  const auto found = response.values.find(id);
  if (found == response.values.end() || found->second.size() != size) {
    throw ProtocolError("missing or malformed response value");
  }
  return found->second;
}

uint16_t uint16_be(const std::vector<uint8_t>& value) {
  return static_cast<uint16_t>((static_cast<uint16_t>(value[0]) << 8) | value[1]);
}

std::vector<uint8_t> gfloat_bytes(double value) {
  const uint16_t encoded = encode_gfloat(value);
  return {static_cast<uint8_t>(encoded >> 8), static_cast<uint8_t>(encoded)};
}

std::optional<double> optional_gfloat(const Response& response, uint8_t id) {
  const auto found = response.values.find(id);
  if (found == response.values.end() || found->second.empty()) {
    return std::nullopt;
  }
  if (found->second.size() != 2) {
    throw ProtocolError("malformed GFLOAT response value");
  }
  return decode_gfloat(uint16_be(found->second));
}

std::optional<double> sensor_value(const Response& response, uint8_t id) {
  const auto found = response.values.find(id);
  if (found == response.values.end() || found->second.empty() ||
      (found->second.size() == 1 && found->second[0] == 0xff)) {
    return std::nullopt;
  }
  if (found->second.size() == 1) {
    return static_cast<double>(static_cast<int8_t>(found->second[0]));
  }
  if (found->second.size() == 2) {
    return decode_gfloat(uint16_be(found->second));
  }
  throw ProtocolError("malformed sensor response value");
}

uint64_t unix_time_seconds() {
  return std::chrono::duration_cast<std::chrono::seconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}
}  // namespace

Controller::Controller(ProtocolTransport& transport) : transport_(transport) {}

Response Controller::call(uint16_t function, const Arguments& arguments) {
  return transport_.transact(function, arguments);
}

bool Controller::read_power() {
  const Response response = call(kGetPower);
  const auto& value = required(response, kPowerValue, 1);
  if (value[0] > 1) {
    throw ProtocolError("invalid power value");
  }
  return value[0] == 1;
}

Mode Controller::read_mode() {
  const Response response = call(kGetMode);
  const auto& value = required(response, kModeValue, 1);
  if (value[0] > static_cast<uint8_t>(Mode::Ventilation)) {
    throw ProtocolError("invalid operation mode");
  }
  return static_cast<Mode>(value[0]);
}

Controller::Setpoints Controller::read_setpoints() {
  const Response response = call(kGetSetpoint);
  return {decode_gfloat(uint16_be(required(response, kCoolingSetpoint, 2))),
          decode_gfloat(uint16_be(required(response, kHeatingSetpoint, 2))),
          optional_gfloat(response, kCoolingLowerLimit),
          optional_gfloat(response, kCoolingUpperLimit),
          optional_gfloat(response, kHeatingLowerLimit),
          optional_gfloat(response, kHeatingUpperLimit)};
}

void Controller::read_sensors(Status& status) {
  const Response response = call(kGetSensors);
  status.indoor = sensor_value(response, kIndoorTemperature);
  status.outdoor = sensor_value(response, kOutdoorTemperature);
}

Status Controller::refresh(Status status) {
  std::lock_guard<std::mutex> lock(transaction_mutex_);
  status.power = read_power();
  status.mode = read_mode();
  const Setpoints setpoints = read_setpoints();
  if (*status.mode == Mode::Heat) {
    status.target = setpoints.heating;
  } else if (*status.mode == Mode::Cool || *status.mode == Mode::Auto) {
    status.target = setpoints.cooling;
  } else {
    status.target.reset();
  }
  read_sensors(status);
  status.last_updated = unix_time_seconds();
  status.last_error.reset();
  return status;
}

Status Controller::set_power(Status status, bool enabled) {
  std::lock_guard<std::mutex> lock(transaction_mutex_);
  call(kSetPower, {{kPowerValue, {static_cast<uint8_t>(enabled)}}});
  if (read_power() != enabled) {
    throw DeviceRejected("device did not apply power change");
  }
  status.power = enabled;
  status.last_updated = unix_time_seconds();
  status.last_error.reset();
  return status;
}

Status Controller::set_mode(Status status, Mode mode) {
  std::lock_guard<std::mutex> lock(transaction_mutex_);
  call(kSetMode, {{kModeValue, {static_cast<uint8_t>(mode)}}});
  if (read_mode() != mode) {
    throw DeviceRejected("device did not apply operation mode change");
  }
  status.mode = mode;
  const Setpoints setpoints = read_setpoints();
  if (mode == Mode::Heat) {
    status.target = setpoints.heating;
  } else if (mode == Mode::Cool || mode == Mode::Auto) {
    status.target = setpoints.cooling;
  } else {
    status.target.reset();
  }
  status.last_updated = unix_time_seconds();
  status.last_error.reset();
  return status;
}

Status Controller::set_target_temperature(Status status, double celsius) {
  if (!std::isfinite(celsius)) {
    throw DeviceRejected("target temperature must be finite");
  }
  std::lock_guard<std::mutex> lock(transaction_mutex_);
  const Mode mode = read_mode();
  if (!supports_setpoint(mode)) {
    throw DeviceRejected("target temperature is unavailable in this operation mode");
  }
  const Setpoints setpoints = read_setpoints();
  const auto minimum = mode == Mode::Heat ? setpoints.heating_min : setpoints.cooling_min;
  const auto maximum = mode == Mode::Heat ? setpoints.heating_max : setpoints.cooling_max;
  if ((minimum && celsius < *minimum) || (maximum && celsius > *maximum)) {
    throw DeviceRejected("target temperature is outside the device limits");
  }

  Arguments arguments;
  if (mode == Mode::Cool || mode == Mode::Auto) {
    arguments[kCoolingSetpoint] = gfloat_bytes(celsius);
  }
  if (mode == Mode::Heat || mode == Mode::Auto) {
    arguments[kHeatingSetpoint] = gfloat_bytes(celsius);
  }
  call(kSetSetpoint, arguments);
  const Setpoints verified = read_setpoints();
  const bool cooling_matches =
      mode == Mode::Heat || std::fabs(verified.cooling - celsius) <= kGfloatStep;
  const bool heating_matches =
      mode == Mode::Cool || std::fabs(verified.heating - celsius) <= kGfloatStep;
  if (!cooling_matches || !heating_matches) {
    throw DeviceRejected("device did not apply target temperature change");
  }
  status.mode = mode;
  status.target = celsius;
  status.last_updated = unix_time_seconds();
  status.last_error.reset();
  return status;
}
}  // namespace madoka
