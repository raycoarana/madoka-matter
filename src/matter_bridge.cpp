#include "madoka/matter_bridge.hpp"

#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>

namespace madoka::matter {
namespace {
constexpr const char* kDestination = "org.madoka.Bridge1";
constexpr const char* kPath = "/org/madoka/Bridge1";
constexpr const char* kInterface = "org.madoka.Bridge1";

void check(int result, const char* operation) {
  if (result < 0) {
    throw std::runtime_error(std::string(operation) + ": " + std::strerror(-result));
  }
}
}  // namespace

std::optional<int16_t> to_centi_celsius(double celsius) {
  if (!std::isfinite(celsius)) {
    return std::nullopt;
  }
  const double scaled = std::round(celsius * 100.0);
  if (scaled < std::numeric_limits<int16_t>::min() ||
      scaled > std::numeric_limits<int16_t>::max()) {
    return std::nullopt;
  }
  return static_cast<int16_t>(scaled);
}

int16_t normalize_madoka_setpoint(int16_t centi_celsius) {
  constexpr int16_t kCentiPerDegree = 100;
  const int32_t value = centi_celsius;
  const int32_t rounded = value >= 0 ? (value + kCentiPerDegree / 2) / kCentiPerDegree
                                     : (value - kCentiPerDegree / 2) / kCentiPerDegree;
  return static_cast<int16_t>(rounded * kCentiPerDegree);
}

std::optional<SystemMode> to_matter_mode(const std::string& mode) {
  if (mode == "auto") {
    return SystemMode::Auto;
  }
  if (mode == "cool") {
    return SystemMode::Cool;
  }
  if (mode == "heat") {
    return SystemMode::Heat;
  }
  if (mode == "fan" || mode == "ventilation") {
    return SystemMode::FanOnly;
  }
  if (mode == "dry") {
    return SystemMode::Dry;
  }
  return std::nullopt;
}

std::optional<std::string> to_madoka_mode(SystemMode mode) {
  switch (mode) {
    case SystemMode::Auto:
      return "auto";
    case SystemMode::Cool:
      return "cool";
    case SystemMode::Heat:
      return "heat";
    case SystemMode::FanOnly:
      return "fan";
    case SystemMode::Dry:
      return "dry";
    case SystemMode::Off:
      return std::nullopt;
  }
  return std::nullopt;
}

MatterBridge::MatterBridge(StatusCallback callback) : callback_(std::move(callback)) {}

MatterBridge::~MatterBridge() {
  stop();
}

bool MatterBridge::start() {
  if (worker_.joinable()) {
    return true;
  }
  stopping_ = false;
  worker_ = std::thread(&MatterBridge::run, this);
  return true;
}

void MatterBridge::stop() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
  }
  wake_.notify_all();
  if (worker_.joinable()) {
    worker_.join();
  }
}

void MatterBridge::set_power(bool enabled) {
  enqueue({CommandType::Power, enabled});
}

void MatterBridge::set_target_temperature(int16_t centi_celsius) {
  Command command{CommandType::Temperature};
  command.temperature = normalize_madoka_setpoint(centi_celsius);
  enqueue(command);
}

void MatterBridge::set_mode(SystemMode mode) {
  if (mode == SystemMode::Off) {
    set_power(false);
    return;
  }
  set_power(true);
  Command command{CommandType::Mode};
  command.mode = mode;
  enqueue(command);
}

void MatterBridge::enqueue(Command command) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_) {
      return;
    }
    commands_.push_back(command);
  }
  wake_.notify_one();
}

int MatterBridge::status_changed(sd_bus_message* message, void* userdata, sd_bus_error*) {
  try {
    static_cast<MatterBridge*>(userdata)->consume_status(message);
  } catch (const std::exception& exception) {
    static_cast<MatterBridge*>(userdata)->report_error(exception.what());
  }
  return 0;
}

void MatterBridge::run() {
  try {
    check(sd_bus_default_system(&bus_), "connect to system D-Bus");
    check(sd_bus_match_signal(bus_, &signal_slot_, kDestination, kPath, kInterface, "StatusChanged",
                              status_changed, this),
          "subscribe to bridge status");
    enqueue({CommandType::Refresh});
    while (true) {
      while (sd_bus_process(bus_, nullptr) > 0) {
      }
      Command command;
      bool have_command = false;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        if (stopping_) {
          break;
        }
        if (commands_.empty()) {
          wake_.wait_for(lock, std::chrono::milliseconds(200));
        }
        if (stopping_) {
          break;
        }
        if (!commands_.empty()) {
          command = commands_.front();
          commands_.pop_front();
          have_command = true;
        }
      }
      if (have_command) {
        execute(command);
      }
    }
  } catch (const std::exception& exception) {
    report_error(exception.what());
  }
  sd_bus_slot_unref(signal_slot_);
  signal_slot_ = nullptr;
  sd_bus_flush_close_unref(bus_);
  bus_ = nullptr;
}

void MatterBridge::execute(const Command& command) {
  sd_bus_error error = SD_BUS_ERROR_NULL;
  sd_bus_message* reply = nullptr;
  int result = 0;
  switch (command.type) {
    case CommandType::Refresh:
      result = sd_bus_call_method(bus_, kDestination, kPath, kInterface, "GetStatus", &error,
                                  &reply, "b", 0);
      break;
    case CommandType::Power:
      result = sd_bus_call_method(bus_, kDestination, kPath, kInterface, "SetPower", &error, &reply,
                                  "b", command.enabled);
      break;
    case CommandType::Temperature:
      result = sd_bus_call_method(bus_, kDestination, kPath, kInterface, "SetTargetTemperature",
                                  &error, &reply, "d", command.temperature / 100.0);
      break;
    case CommandType::Mode: {
      const auto mode = to_madoka_mode(command.mode);
      if (!mode) {
        return;
      }
      result = sd_bus_call_method(bus_, kDestination, kPath, kInterface, "SetOperationMode", &error,
                                  &reply, "s", mode->c_str());
      break;
    }
  }
  if (result < 0) {
    report_error(error.message ? error.message : std::strerror(-result));
  } else {
    consume_status(reply);
  }
  sd_bus_error_free(&error);
  sd_bus_message_unref(reply);
}

void MatterBridge::consume_status(sd_bus_message* message) {
  ThermostatState state;
  check(sd_bus_message_enter_container(message, 'a', "{sv}"), "read status dictionary");
  while (sd_bus_message_enter_container(message, 'e', "sv") > 0) {
    const char* key = nullptr;
    check(sd_bus_message_read(message, "s", &key), "read status key");
    check(sd_bus_message_enter_container(message, 'v', nullptr), "read status value");
    const std::string name = key ? key : "";
    if (name == "paired") {
      int value = 0;
      check(sd_bus_message_read(message, "b", &value), "read paired");
      state.paired = value != 0;
    } else if (name == "connection") {
      const char* value = nullptr;
      check(sd_bus_message_read(message, "s", &value), "read connection");
      state.connected = value && std::string(value) == "connected";
    } else if (name == "power") {
      const char* value = nullptr;
      check(sd_bus_message_read(message, "s", &value), "read power");
      if (value && *value) {
        state.power = std::string(value) == "on";
      }
    } else if (name == "operation_mode") {
      const char* value = nullptr;
      check(sd_bus_message_read(message, "s", &value), "read operation mode");
      if (value) {
        state.mode = to_matter_mode(value);
      }
    } else if (name == "target_temperature_c" || name == "indoor_temperature_c" ||
               name == "outdoor_temperature_c") {
      double value = 0;
      check(sd_bus_message_read(message, "d", &value), "read temperature");
      auto converted = to_centi_celsius(value);
      if (name == "target_temperature_c") {
        state.target_centi_celsius = converted;
      }
      if (name == "indoor_temperature_c") {
        state.indoor_centi_celsius = converted;
      }
      if (name == "outdoor_temperature_c") {
        state.outdoor_centi_celsius = converted;
      }
    } else if (name == "last_error") {
      const char* value = nullptr;
      check(sd_bus_message_read(message, "s", &value), "read last error");
      if (value && *value) {
        state.error = value;
      }
    } else {
      check(sd_bus_message_skip(message, nullptr), "skip status value");
    }
    check(sd_bus_message_exit_container(message), "finish status value");
    check(sd_bus_message_exit_container(message), "finish status entry");
  }
  check(sd_bus_message_exit_container(message), "finish status dictionary");
  if (state.power && !*state.power) {
    state.mode = SystemMode::Off;
  }
  callback_(state);
}

void MatterBridge::report_error(const std::string& message) {
  ThermostatState state;
  state.error = message;
  callback_(state);
}

}  // namespace madoka::matter
