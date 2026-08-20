#include <systemd/sd-bus.h>

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "madoka/protocol.hpp"
#include "madoka/state.hpp"

namespace {
constexpr const char* kBusName = "org.madoka.Bridge1";
constexpr const char* kObjectPath = "/org/madoka/Bridge1";
constexpr const char* kInterface = "org.madoka.Bridge1";
bool json_output = false;

struct ScanResult {
  std::optional<std::string> address;
  std::optional<std::string> name;
  std::optional<int16_t> rssi;
};

struct PairCall {
  std::string address;
  std::string error_name;
  std::string error_message;
  uint32_t passkey = 0;
  bool code_received = false;
  bool complete = false;
};

int skip_current(sd_bus_message* message, char type, const char* contents) {
  std::string signature;
  if (type == 'a') {
    signature = "a" + std::string(contents ? contents : "");
  } else if (type == 'r') {
    signature = "(" + std::string(contents ? contents : "") + ")";
  } else if (type == 'e') {
    signature = "{" + std::string(contents ? contents : "") + "}";
  } else {
    signature.assign(1, type);
  }
  return sd_bus_message_skip(message, signature.c_str());
}

std::string json_escape(const std::string& value) {
  std::ostringstream output;
  for (const unsigned char character : value) {
    switch (character) {
      case '"':
        output << "\\\"";
        break;
      case '\\':
        output << "\\\\";
        break;
      case '\n':
        output << "\\n";
        break;
      case '\r':
        output << "\\r";
        break;
      case '\t':
        output << "\\t";
        break;
      default:
        if (character < 0x20) {
          output << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                 << static_cast<unsigned>(character) << std::dec;
        } else {
          output << character;
        }
    }
  }
  return output.str();
}

int fail(int exit_code, const std::string& error_code, const std::string& message) {
  if (json_output) {
    std::cerr << "{\"ok\":false,\"error\":{\"code\":\"" << json_escape(error_code)
              << "\",\"message\":\"" << json_escape(message) << "\"}}\n";
  } else {
    std::cerr << "madokactl: " << message << '\n';
  }
  return exit_code;
}

void usage() {
  std::cout << "Usage: madokactl [--json] scan [--timeout SECONDS]\n"
               "       madokactl [--json] pair ADDRESS [--yes]\n"
               "       madokactl [--json] unpair\n"
               "       madokactl [--json] status [--refresh]\n"
               "       madokactl [--json] power on|off\n"
               "       madokactl [--json] temperature CELSIUS\n"
               "       madokactl [--json] mode fan|dry|auto|cool|heat|ventilation\n";
}

int map_error_name(const std::string& name) {
  if (name.find("PermissionDenied") != std::string::npos || name == SD_BUS_ERROR_ACCESS_DENIED) {
    return 6;
  }
  if (name.find("NotPaired") != std::string::npos) {
    return 3;
  }
  if (name.find("Unavailable") != std::string::npos || name.find("Timeout") != std::string::npos ||
      name == SD_BUS_ERROR_NO_REPLY || name == SD_BUS_ERROR_SERVICE_UNKNOWN) {
    return 4;
  }
  return 5;
}

int map_error(const sd_bus_error& error) {
  return map_error_name(error.name ? error.name : "");
}

int pairing_code(sd_bus_message* message, void* userdata, sd_bus_error*) {
  auto* call = static_cast<PairCall*>(userdata);
  const char* address = nullptr;
  uint32_t passkey = 0;
  const int result = sd_bus_message_read(message, "su", &address, &passkey);
  if (result < 0 || !address || call->address != address) {
    return 0;
  }
  call->passkey = passkey;
  call->code_received = true;
  std::ostringstream code;
  code << std::setw(6) << std::setfill('0') << passkey;
  if (json_output) {
    std::cerr << "Expected Madoka pairing code for " << address << ": " << code.str() << '\n';
  } else {
    std::cout << "Expected Madoka pairing code: " << code.str() << '\n'
              << "Confirm that this exact code appears on the Madoka display.\n";
  }
  return 0;
}

int pairing_complete(sd_bus_message* message, void* userdata, sd_bus_error*) {
  auto* call = static_cast<PairCall*>(userdata);
  if (const sd_bus_error* error = sd_bus_message_get_error(message)) {
    call->error_name = error->name ? error->name : "";
    call->error_message = error->message ? error->message : "pairing failed";
  }
  call->complete = true;
  return 0;
}

int read_status_value(sd_bus_message* message, const std::string& key, madoka::Status& status) {
  char type = 0;
  const char* contents = nullptr;
  int result = sd_bus_message_peek_type(message, &type, &contents);
  if (result < 0) {
    return result;
  }
  if (key == "paired" && type == 'b') {
    int value = 0;
    result = sd_bus_message_read(message, "b", &value);
    status.paired = value != 0;
    return result;
  }
  if ((key == "address" || key == "name" || key == "connection" || key == "power" ||
       key == "operation_mode" || key == "last_error") &&
      type == 's') {
    const char* raw = nullptr;
    result = sd_bus_message_read(message, "s", &raw);
    if (result < 0) {
      return result;
    }
    const std::string value = raw ? raw : "";
    if (key == "address") {
      status.address = value.empty() ? std::nullopt : std::optional<std::string>(value);
    } else if (key == "name") {
      status.name = value.empty() ? std::nullopt : std::optional<std::string>(value);
    } else if (key == "connection") {
      status.connection = value;
    } else if (key == "power") {
      status.power = value.empty() ? std::nullopt : std::optional<bool>(value == "on");
    } else if (key == "operation_mode") {
      status.mode = value.empty() ? std::nullopt : madoka::parse_mode(value.c_str());
    } else {
      status.last_error = value.empty() ? std::nullopt : std::optional<std::string>(value);
    }
    return result;
  }
  if ((key == "target_temperature_c" || key == "indoor_temperature_c" ||
       key == "outdoor_temperature_c") &&
      type == 'd') {
    double value = 0;
    result = sd_bus_message_read(message, "d", &value);
    const std::optional<double> decoded =
        std::isfinite(value) ? std::optional<double>(value) : std::nullopt;
    if (key == "target_temperature_c") {
      status.target = decoded;
    } else if (key == "indoor_temperature_c") {
      status.indoor = decoded;
    } else {
      status.outdoor = decoded;
    }
    return result;
  }
  if (key == "last_updated" && type == 't') {
    uint64_t value = 0;
    result = sd_bus_message_read(message, "t", &value);
    status.last_updated = value == 0 ? std::nullopt : std::optional<uint64_t>(value);
    return result;
  }
  return skip_current(message, type, contents);
}

int read_status(sd_bus_message* message, madoka::Status& status) {
  int result = sd_bus_message_enter_container(message, 'a', "{sv}");
  if (result < 0) {
    return result;
  }
  while ((result = sd_bus_message_enter_container(message, 'e', "sv")) > 0) {
    const char* key = nullptr;
    if ((result = sd_bus_message_read(message, "s", &key)) < 0 ||
        (result = sd_bus_message_enter_container(message, 'v', nullptr)) < 0 ||
        (result = read_status_value(message, key ? key : "", status)) < 0 ||
        (result = sd_bus_message_exit_container(message)) < 0 ||
        (result = sd_bus_message_exit_container(message)) < 0) {
      return result;
    }
  }
  if (result < 0) {
    return result;
  }
  return sd_bus_message_exit_container(message);
}

int read_scan_value(sd_bus_message* message, const std::string& key, ScanResult& device) {
  char type = 0;
  const char* contents = nullptr;
  int result = sd_bus_message_peek_type(message, &type, &contents);
  if (result < 0) {
    return result;
  }
  if ((key == "address" || key == "name") && type == 's') {
    const char* value = nullptr;
    result = sd_bus_message_read(message, "s", &value);
    if (result >= 0) {
      if (key == "address") {
        device.address = value ? std::optional<std::string>(value) : std::nullopt;
      } else {
        device.name = value ? std::optional<std::string>(value) : std::nullopt;
      }
    }
    return result;
  }
  if (key == "rssi" && type == 'n') {
    int16_t value = 0;
    result = sd_bus_message_read(message, "n", &value);
    device.rssi = value;
    return result;
  }
  return skip_current(message, type, contents);
}

int read_scan_results(sd_bus_message* message, std::vector<ScanResult>& devices) {
  int result = sd_bus_message_enter_container(message, 'a', "a{sv}");
  if (result < 0) {
    return result;
  }
  while ((result = sd_bus_message_enter_container(message, 'a', "{sv}")) > 0) {
    ScanResult device;
    while ((result = sd_bus_message_enter_container(message, 'e', "sv")) > 0) {
      const char* key = nullptr;
      if ((result = sd_bus_message_read(message, "s", &key)) < 0 ||
          (result = sd_bus_message_enter_container(message, 'v', nullptr)) < 0 ||
          (result = read_scan_value(message, key ? key : "", device)) < 0 ||
          (result = sd_bus_message_exit_container(message)) < 0 ||
          (result = sd_bus_message_exit_container(message)) < 0) {
        return result;
      }
    }
    if (result < 0 || (result = sd_bus_message_exit_container(message)) < 0) {
      return result;
    }
    devices.push_back(std::move(device));
  }
  if (result < 0) {
    return result;
  }
  return sd_bus_message_exit_container(message);
}

void print_status(const madoka::Status& status) {
  if (json_output) {
    std::cout << madoka::status_json(status) << '\n';
    return;
  }
  std::cout << "Paired: " << (status.paired ? "yes" : "no") << '\n'
            << "Address: " << status.address.value_or("-") << '\n'
            << "Name: " << status.name.value_or("-") << '\n'
            << "Connection: " << status.connection << '\n'
            << "Power: " << (status.power ? (*status.power ? "on" : "off") : "-") << '\n'
            << "Mode: " << (status.mode ? madoka::mode_name(*status.mode) : "-") << '\n'
            << "Target: ";
  if (status.target) {
    std::cout << *status.target << " C";
  } else {
    std::cout << '-';
  }
  std::cout << '\n';
  if (status.last_error) {
    std::cout << "Error: " << *status.last_error << '\n';
  }
}

void print_scan_results(const std::vector<ScanResult>& devices) {
  if (json_output) {
    std::cout << "{\"ok\":true,\"devices\":[";
    for (size_t index = 0; index < devices.size(); ++index) {
      if (index != 0) {
        std::cout << ',';
      }
      const auto& device = devices[index];
      std::cout << "{\"address\":";
      if (device.address) {
        std::cout << '"' << json_escape(*device.address) << '"';
      } else {
        std::cout << "null";
      }
      std::cout << ",\"name\":";
      if (device.name) {
        std::cout << '"' << json_escape(*device.name) << '"';
      } else {
        std::cout << "null";
      }
      std::cout << ",\"rssi\":";
      if (device.rssi) {
        std::cout << *device.rssi;
      } else {
        std::cout << "null";
      }
      std::cout << '}';
    }
    std::cout << "]}\n";
    return;
  }
  if (devices.empty()) {
    std::cout << "No Madoka devices found\n";
    return;
  }
  for (const auto& device : devices) {
    std::cout << device.address.value_or("-") << "  " << device.name.value_or("Madoka");
    if (device.rssi) {
      std::cout << "  " << *device.rssi << " dBm";
    }
    std::cout << '\n';
  }
}
}  // namespace

int main(int argc, char** argv) {
  std::vector<std::string> arguments(argv + 1, argv + argc);
  for (auto iterator = arguments.begin(); iterator != arguments.end();) {
    if (*iterator == "--json") {
      json_output = true;
      iterator = arguments.erase(iterator);
    } else {
      ++iterator;
    }
  }
  if (arguments.size() == 1 && arguments[0] == "--version") {
    std::cout << "madokactl 0.1.0\n";
    return 0;
  }
  if (arguments.empty() || arguments[0] == "--help") {
    usage();
    return arguments.empty() ? 2 : 0;
  }

  std::string method;
  std::string signature;
  int boolean_value = 0;
  uint32_t unsigned_value = 10;
  double double_value = 0;
  const char* string_value = nullptr;
  bool returns_status = false;
  bool returns_scan = false;

  if (arguments[0] == "scan") {
    method = "Scan";
    signature = "u";
    returns_scan = true;
    if (arguments.size() == 3 && arguments[1] == "--timeout") {
      char* end = nullptr;
      const unsigned long timeout = std::strtoul(arguments[2].c_str(), &end, 10);
      if (!end || *end || timeout < 1 || timeout > 300) {
        return fail(2, "invalid_arguments", "timeout must be 1..300 seconds");
      }
      unsigned_value = static_cast<uint32_t>(timeout);
    } else if (arguments.size() != 1) {
      return fail(2, "invalid_arguments", "invalid scan arguments");
    }
  } else if (arguments[0] == "status") {
    method = "GetStatus";
    signature = "b";
    returns_status = true;
    boolean_value = arguments.size() == 2 && arguments[1] == "--refresh";
    if (arguments.size() > 2 || (arguments.size() == 2 && !boolean_value)) {
      return fail(2, "invalid_arguments", "invalid status arguments");
    }
  } else if (arguments[0] == "pair") {
    if (arguments.size() < 2 || arguments.size() > 3 ||
        (arguments.size() == 3 && arguments[2] != "--yes")) {
      return fail(2, "invalid_arguments", "pair requires ADDRESS [--yes]");
    }
    if (arguments.size() != 3) {
      std::cout << "Authorize pairing with " << arguments[1] << "? [y/N] ";
      std::string confirmation;
      std::getline(std::cin, confirmation);
      if (confirmation != "y" && confirmation != "Y" && confirmation != "yes") {
        return fail(2, "cancelled", "pairing cancelled");
      }
      std::cout << "Now confirm the pairing code on the Madoka display.\n";
    }
    method = "Pair";
    signature = "s";
    string_value = arguments[1].c_str();
  } else if (arguments[0] == "unpair") {
    if (arguments.size() != 1) {
      return fail(2, "invalid_arguments", "unpair takes no arguments");
    }
    method = "Unpair";
  } else if (arguments[0] == "power") {
    if (arguments.size() != 2 || (arguments[1] != "on" && arguments[1] != "off")) {
      return fail(2, "invalid_arguments", "power must be on or off");
    }
    method = "SetPower";
    signature = "b";
    boolean_value = arguments[1] == "on";
    returns_status = true;
  } else if (arguments[0] == "temperature") {
    if (arguments.size() != 2) {
      return fail(2, "invalid_arguments", "temperature requires CELSIUS");
    }
    char* end = nullptr;
    double_value = std::strtod(arguments[1].c_str(), &end);
    if (!end || *end || !std::isfinite(double_value)) {
      return fail(2, "invalid_arguments", "temperature must be finite");
    }
    method = "SetTargetTemperature";
    signature = "d";
    returns_status = true;
  } else if (arguments[0] == "mode") {
    if (arguments.size() != 2 || !madoka::parse_mode(arguments[1].c_str())) {
      return fail(2, "invalid_arguments", "invalid operation mode");
    }
    method = "SetOperationMode";
    signature = "s";
    string_value = arguments[1].c_str();
    returns_status = true;
  } else {
    return fail(2, "invalid_arguments", "unknown command");
  }

  sd_bus* bus = nullptr;
  sd_bus_error error = SD_BUS_ERROR_NULL;
  sd_bus_message* reply = nullptr;
  int result = sd_bus_default_system(&bus);
  if (result >= 0) {
    uint64_t timeout_usec = 25ULL * 1000 * 1000;
    if (returns_scan) {
      timeout_usec = (static_cast<uint64_t>(unsigned_value) + 5) * 1000 * 1000;
    } else if (method == "Pair") {
      timeout_usec = 70ULL * 1000 * 1000;
    }
    result = sd_bus_set_method_call_timeout(bus, timeout_usec);
  }
  if (result >= 0 && method == "Pair") {
    PairCall pair_call;
    pair_call.address = string_value;
    sd_bus_slot* signal_slot = nullptr;
    sd_bus_slot* call_slot = nullptr;
    result = sd_bus_match_signal(bus, &signal_slot, nullptr, kObjectPath, kInterface, "PairingCode",
                                 pairing_code, &pair_call);
    if (result >= 0) {
      result =
          sd_bus_call_method_async(bus, &call_slot, kBusName, kObjectPath, kInterface,
                                   method.c_str(), pairing_complete, &pair_call, "s", string_value);
    }
    while (result >= 0 && !pair_call.complete) {
      while ((result = sd_bus_process(bus, nullptr)) > 0) {
      }
      if (result >= 0 && !pair_call.complete) {
        result = sd_bus_wait(bus, 1000000);
      }
    }
    sd_bus_slot_unref(call_slot);
    sd_bus_slot_unref(signal_slot);
    sd_bus_unref(bus);
    if (result < 0 || !pair_call.error_name.empty()) {
      const int exit_code = pair_call.error_name.empty() ? 4 : map_error_name(pair_call.error_name);
      return fail(
          exit_code,
          exit_code == 6   ? "permission_denied"
          : exit_code == 3 ? "not_paired"
          : exit_code == 4 ? "unavailable"
                           : "device_rejected",
          pair_call.error_message.empty() ? std::strerror(-result) : pair_call.error_message);
    }
    if (json_output) {
      std::cout << "{\"ok\":true,\"pairing_code\":";
      if (pair_call.code_received) {
        std::cout << '"' << std::setw(6) << std::setfill('0') << pair_call.passkey << '"';
      } else {
        std::cout << "null";
      }
      std::cout << "}\n";
    } else if (!pair_call.code_received) {
      std::cout << "Already paired\n";
    } else {
      std::cout << "Pairing complete\n";
    }
    return 0;
  }
  if (result >= 0) {
    if (signature == "u") {
      result = sd_bus_call_method(bus, kBusName, kObjectPath, kInterface, method.c_str(), &error,
                                  &reply, "u", unsigned_value);
    } else if (signature == "b") {
      result = sd_bus_call_method(bus, kBusName, kObjectPath, kInterface, method.c_str(), &error,
                                  &reply, "b", boolean_value);
    } else if (signature == "d") {
      result = sd_bus_call_method(bus, kBusName, kObjectPath, kInterface, method.c_str(), &error,
                                  &reply, "d", double_value);
    } else if (signature == "s") {
      result = sd_bus_call_method(bus, kBusName, kObjectPath, kInterface, method.c_str(), &error,
                                  &reply, "s", string_value);
    } else {
      result = sd_bus_call_method(bus, kBusName, kObjectPath, kInterface, method.c_str(), &error,
                                  &reply, "");
    }
  }
  if (result < 0) {
    const int exit_code = error.name ? map_error(error) : 4;
    const std::string message = error.message ? error.message : std::strerror(-result);
    sd_bus_error_free(&error);
    sd_bus_message_unref(reply);
    sd_bus_unref(bus);
    return fail(exit_code,
                exit_code == 6   ? "permission_denied"
                : exit_code == 3 ? "not_paired"
                : exit_code == 4 ? "unavailable"
                                 : "device_rejected",
                message);
  }

  if (returns_status) {
    madoka::Status status;
    result = read_status(reply, status);
    if (result >= 0) {
      print_status(status);
    }
  } else if (returns_scan) {
    std::vector<ScanResult> devices;
    result = read_scan_results(reply, devices);
    if (result >= 0) {
      print_scan_results(devices);
    }
  } else if (json_output) {
    std::cout << "{\"ok\":true}\n";
  } else {
    std::cout << "OK\n";
  }

  sd_bus_error_free(&error);
  sd_bus_message_unref(reply);
  sd_bus_unref(bus);
  if (result < 0) {
    return fail(5, "invalid_response", std::strerror(-result));
  }
  return 0;
}
