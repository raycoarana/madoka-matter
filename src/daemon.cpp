#include <pwd.h>
#include <systemd/sd-bus.h>
#include <unistd.h>

#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>

#include "madoka/bluez.hpp"
#include "madoka/controller.hpp"
#include "madoka/state.hpp"

using madoka::Status;
static std::atomic_bool running{true};
static Status state;
static constexpr const char* kStateFile = "/var/lib/madoka-bridge/device";
static std::unique_ptr<madoka::BluezTransport> transport;
static std::unique_ptr<madoka::Controller> controller;
static sd_bus* service_bus = nullptr;

static void ensure_transport() {
  if (!transport) {
    transport = std::make_unique<madoka::BluezTransport>();
    controller = std::make_unique<madoka::Controller>(*transport);
  }
}

static void ensure_connected() {
  if (!state.paired || !state.address) {
    throw std::runtime_error("no Madoka is paired");
  }
  ensure_transport();
  if (!transport->connected()) {
    state.connection = "connecting";
    transport->select(*state.address);
    transport->connect();
    state.name = transport->selected_name();
    state.connection = "connected";
  }
}

static bool valid_address(const std::string& address) {
  if (address.size() != 17) {
    return false;
  }
  for (size_t index = 0; index < address.size(); ++index) {
    if ((index + 1) % 3 == 0) {
      if (address[index] != ':') {
        return false;
      }
    } else if (!std::isxdigit(static_cast<unsigned char>(address[index]))) {
      return false;
    }
  }
  return true;
}

static int append_opt_string(sd_bus_message* m, const char* key,
                             const std::optional<std::string>& v) {
  int r = sd_bus_message_open_container(m, 'e', "sv");
  if (r < 0) {
    return r;
  }
  r = sd_bus_message_append(m, "s", key);
  if (r < 0) {
    return r;
  }
  r = sd_bus_message_open_container(m, 'v', "s");
  if (r < 0) {
    return r;
  }
  r = sd_bus_message_append(m, "s", v ? v->c_str() : "");
  if (r < 0) {
    return r;
  }
  if ((r = sd_bus_message_close_container(m)) < 0) {
    return r;
  }
  return sd_bus_message_close_container(m);
}
static int append_status(sd_bus_message* m) {
  int r = sd_bus_message_open_container(m, 'a', "{sv}");
  if (r < 0) {
    return r;
  }
#define ENTRY(KEY, SIG, VAL)                                   \
  do {                                                         \
    if ((r = sd_bus_message_open_container(m, 'e', "sv")) < 0) \
      return r;                                                \
    if ((r = sd_bus_message_append(m, "s", KEY)) < 0)          \
      return r;                                                \
    if ((r = sd_bus_message_open_container(m, 'v', SIG)) < 0)  \
      return r;                                                \
    if ((r = sd_bus_message_append(m, SIG, VAL)) < 0)          \
      return r;                                                \
    if ((r = sd_bus_message_close_container(m)) < 0)           \
      return r;                                                \
    if ((r = sd_bus_message_close_container(m)) < 0)           \
      return r;                                                \
  } while (0)
  ENTRY("paired", "b", state.paired);
  if ((r = append_opt_string(m, "address", state.address)) < 0) {
    return r;
  }
  if ((r = append_opt_string(m, "name", state.name)) < 0) {
    return r;
  }
  ENTRY("connection", "s", state.connection.c_str());
  ENTRY("power", "s", state.power ? (*state.power ? "on" : "off") : "");
  ENTRY("operation_mode", "s", state.mode ? madoka::mode_name(*state.mode) : "");
  ENTRY("target_temperature_c", "d", state.target.value_or(__builtin_nan("")));
  ENTRY("indoor_temperature_c", "d", state.indoor.value_or(__builtin_nan("")));
  ENTRY("outdoor_temperature_c", "d", state.outdoor.value_or(__builtin_nan("")));
  ENTRY("last_updated", "t", state.last_updated.value_or(0));
  if ((r = append_opt_string(m, "last_error", state.last_error)) < 0) {
    return r;
  }
#undef ENTRY
  return sd_bus_message_close_container(m);
}
static int reply_status(sd_bus_message* call) {
  sd_bus_message* reply = nullptr;
  int r = sd_bus_message_new_method_return(call, &reply);
  if (r >= 0) {
    r = append_status(reply);
  }
  if (r >= 0) {
    r = sd_bus_send(nullptr, reply, nullptr);
  }
  sd_bus_message_unref(reply);
  return r;
}
static void emit_status_changed() {
  if (!service_bus) {
    return;
  }
  sd_bus_message* signal = nullptr;
  int result = sd_bus_message_new_signal(service_bus, &signal, "/org/madoka/Bridge1",
                                         "org.madoka.Bridge1", "StatusChanged");
  if (result >= 0) {
    result = append_status(signal);
  }
  if (result >= 0) {
    sd_bus_send(service_bus, signal, nullptr);
  }
  sd_bus_message_unref(signal);
}

static int method_error(sd_bus_error* error, const char* name, const std::exception& exception) {
  state.last_error = exception.what();
  return sd_bus_error_setf(error, name, "%s", exception.what());
}
static int authorize(sd_bus_message* m, sd_bus_error* e) {
  sd_bus_creds* creds = nullptr;
  int r = sd_bus_query_sender_creds(m, SD_BUS_CREDS_EUID, &creds);
  uid_t uid = static_cast<uid_t>(-1);
  if (r >= 0) {
    r = sd_bus_creds_get_euid(creds, &uid);
  }
  sd_bus_creds_unref(creds);
  const passwd* matter_user = getpwnam("madoka-matter");
  const bool matter_service = matter_user && uid == matter_user->pw_uid;
  if (r < 0 || (uid != 0 && !matter_service)) {
    return sd_bus_error_set_const(e, "org.madoka.Bridge1.PermissionDenied",
                                  "root privileges required");
  }
  return 0;
}
static int get_status(sd_bus_message* m, void*, sd_bus_error* error) {
  int refresh = 0;
  const int result = sd_bus_message_read(m, "b", &refresh);
  if (result < 0) {
    return result;
  }
  if (refresh) {
    if (!state.paired) {
      return sd_bus_error_set_const(error, "org.madoka.Bridge1.NotPaired", "no Madoka is paired");
    }
    try {
      ensure_connected();
      state = controller->refresh(state);
    } catch (const madoka::ProtocolError& exception) {
      return method_error(error, "org.madoka.Bridge1.DeviceRejected", exception);
    } catch (const std::exception& exception) {
      state.connection = "disconnected";
      return method_error(error, "org.madoka.Bridge1.Unavailable", exception);
    }
  }
  return reply_status(m);
}
static int append_scan_device(sd_bus_message* message, const madoka::DiscoveredDevice& device) {
  int result = sd_bus_message_open_container(message, 'a', "{sv}");
  if (result < 0) {
    return result;
  }
#define DEVICE_ENTRY(KEY, SIG, VALUE)                                       \
  do {                                                                      \
    if ((result = sd_bus_message_open_container(message, 'e', "sv")) < 0 || \
        (result = sd_bus_message_append(message, "s", KEY)) < 0 ||          \
        (result = sd_bus_message_open_container(message, 'v', SIG)) < 0 ||  \
        (result = sd_bus_message_append(message, SIG, VALUE)) < 0 ||        \
        (result = sd_bus_message_close_container(message)) < 0 ||           \
        (result = sd_bus_message_close_container(message)) < 0) {           \
      return result;                                                        \
    }                                                                       \
  } while (0)
  DEVICE_ENTRY("address", "s", device.address.c_str());
  DEVICE_ENTRY("name", "s", device.name.c_str());
  if (device.rssi) {
    DEVICE_ENTRY("rssi", "n", *device.rssi);
  }
  DEVICE_ENTRY("paired", "b", device.paired);
#undef DEVICE_ENTRY
  return sd_bus_message_close_container(message);
}

static int scan(sd_bus_message* m, void*, sd_bus_error* error) {
  uint32_t timeout = 0;
  int r = sd_bus_message_read(m, "u", &timeout);
  if (r < 0) {
    return r;
  }
  if (timeout < 1 || timeout > 300) {
    return sd_bus_error_set_const(error, "org.madoka.Bridge1.InvalidArguments",
                                  "scan timeout must be 1..300 seconds");
  }
  std::vector<madoka::DiscoveredDevice> devices;
  try {
    ensure_transport();
    devices = transport->scan(std::chrono::seconds(timeout));
  } catch (const std::exception& exception) {
    return method_error(error, "org.madoka.Bridge1.Unavailable", exception);
  }
  sd_bus_message* reply = nullptr;
  r = sd_bus_message_new_method_return(m, &reply);
  if (r >= 0) {
    r = sd_bus_message_open_container(reply, 'a', "a{sv}");
  }
  if (r >= 0) {
    for (const auto& device : devices) {
      if ((r = append_scan_device(reply, device)) < 0) {
        break;
      }
    }
  }
  if (r >= 0) {
    r = sd_bus_message_close_container(reply);
  }
  if (r >= 0) {
    r = sd_bus_send(nullptr, reply, nullptr);
  }
  sd_bus_message_unref(reply);
  return r;
}
static int pair_device(sd_bus_message* m, void*, sd_bus_error* e) {
  int r = authorize(m, e);
  if (r < 0) {
    return r;
  }
  const char* addr = nullptr;
  if ((r = sd_bus_message_read(m, "s", &addr)) < 0) {
    return r;
  }
  if (!valid_address(addr ? addr : "")) {
    return sd_bus_error_set_const(e, "org.madoka.Bridge1.InvalidArguments",
                                  "invalid Bluetooth address");
  }
  try {
    ensure_transport();
    transport->pair(addr);
    transport->select(addr);
    transport->connect();
    state.paired = true;
    state.address = addr;
    state.name = transport->selected_name();
    state.connection = "connected";
    state = controller->refresh(state);
    std::ofstream output(kStateFile);
    output << addr << '\n';
    if (!output) {
      throw std::runtime_error("could not persist selected device");
    }
    emit_status_changed();
  } catch (const madoka::ProtocolError& exception) {
    return method_error(e, "org.madoka.Bridge1.DeviceRejected", exception);
  } catch (const std::exception& exception) {
    return method_error(e, "org.madoka.Bridge1.Unavailable", exception);
  }
  return sd_bus_reply_method_return(m, "");
}
static int unpair(sd_bus_message* m, void*, sd_bus_error* e) {
  int r = authorize(m, e);
  if (r < 0) {
    return r;
  }
  try {
    if (state.address) {
      ensure_transport();
      transport->unpair(*state.address);
    }
  } catch (const std::exception& exception) {
    return method_error(e, "org.madoka.Bridge1.Unavailable", exception);
  }
  state = Status{};
  ::unlink(kStateFile);
  emit_status_changed();
  return sd_bus_reply_method_return(m, "");
}
static int set_power(sd_bus_message* m, void*, sd_bus_error* e) {
  int r = authorize(m, e);
  if (r < 0) {
    return r;
  }
  if (!state.paired) {
    return sd_bus_error_set_const(e, "org.madoka.Bridge1.NotPaired", "no Madoka is paired");
  }
  int enabled = 0;
  if ((r = sd_bus_message_read(m, "b", &enabled)) < 0) {
    return r;
  }
  try {
    ensure_connected();
    state = controller->set_power(state, enabled != 0);
    emit_status_changed();
    return reply_status(m);
  } catch (const madoka::DeviceRejected& exception) {
    return method_error(e, "org.madoka.Bridge1.DeviceRejected", exception);
  } catch (const std::exception& exception) {
    state.connection = "disconnected";
    return method_error(e, "org.madoka.Bridge1.Unavailable", exception);
  }
}

static int set_temperature(sd_bus_message* m, void*, sd_bus_error* e) {
  int r = authorize(m, e);
  if (r < 0) {
    return r;
  }
  if (!state.paired) {
    return sd_bus_error_set_const(e, "org.madoka.Bridge1.NotPaired", "no Madoka is paired");
  }
  double celsius = 0;
  if ((r = sd_bus_message_read(m, "d", &celsius)) < 0) {
    return r;
  }
  try {
    ensure_connected();
    state = controller->set_target_temperature(state, celsius);
    emit_status_changed();
    return reply_status(m);
  } catch (const madoka::DeviceRejected& exception) {
    return method_error(e, "org.madoka.Bridge1.DeviceRejected", exception);
  } catch (const std::exception& exception) {
    state.connection = "disconnected";
    return method_error(e, "org.madoka.Bridge1.Unavailable", exception);
  }
}

static int set_mode(sd_bus_message* m, void*, sd_bus_error* e) {
  int r = authorize(m, e);
  if (r < 0) {
    return r;
  }
  if (!state.paired) {
    return sd_bus_error_set_const(e, "org.madoka.Bridge1.NotPaired", "no Madoka is paired");
  }
  const char* raw_mode = nullptr;
  if ((r = sd_bus_message_read(m, "s", &raw_mode)) < 0) {
    return r;
  }
  const auto mode = madoka::parse_mode(raw_mode);
  if (!mode) {
    return sd_bus_error_set_const(e, "org.madoka.Bridge1.InvalidArguments",
                                  "invalid operation mode");
  }
  try {
    ensure_connected();
    state = controller->set_mode(state, *mode);
    emit_status_changed();
    return reply_status(m);
  } catch (const madoka::DeviceRejected& exception) {
    return method_error(e, "org.madoka.Bridge1.DeviceRejected", exception);
  } catch (const std::exception& exception) {
    state.connection = "disconnected";
    return method_error(e, "org.madoka.Bridge1.Unavailable", exception);
  }
}
static const sd_bus_vtable vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Scan", "u", "aa{sv}", scan, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Pair", "s", "", pair_device, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Unpair", "", "", unpair, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetStatus", "b", "a{sv}", get_status, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SetPower", "b", "a{sv}", set_power, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SetTargetTemperature", "d", "a{sv}", set_temperature,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SetOperationMode", "s", "a{sv}", set_mode, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("StatusChanged", "a{sv}", 0),
    SD_BUS_SIGNAL("PairingCode", "su", 0),
    SD_BUS_VTABLE_END};
int main(int argc, char** argv) {
  if (argc > 1 && std::string(argv[1]) == "--version") {
    std::cout << "madoka-bridge 0.1.0\n";
    return 0;
  }
  if (argc > 1 && std::string(argv[1]) == "--help") {
    std::cout << "Usage: madoka-bridge [--help|--version]\n";
    return 0;
  }
  std::ifstream f(kStateFile);
  std::string a;
  if (f >> a) {
    state.paired = true;
    state.address = a;
    state.connection = "disconnected";
  }
  std::signal(SIGINT, [](int) {
    running = false;
  });
  std::signal(SIGTERM, [](int) {
    running = false;
  });
  sd_bus* raw = nullptr;
  sd_bus_slot* slot = nullptr;
  int r = sd_bus_default_system(&raw);
  if (r >= 0) {
    r = sd_bus_add_object_vtable(raw, &slot, "/org/madoka/Bridge1", "org.madoka.Bridge1", vtable,
                                 nullptr);
  }
  if (r >= 0) {
    r = sd_bus_request_name(raw, "org.madoka.Bridge1", 0);
  }
  if (r < 0) {
    std::cerr << "madoka-bridge: " << strerror(-r) << "\n";
    return 1;
  }
  service_bus = raw;
  auto next_connection_attempt = std::chrono::steady_clock::now();
  auto next_poll = std::chrono::steady_clock::now();
  std::chrono::seconds reconnect_delay(1);
  while (running) {
    r = sd_bus_process(raw, nullptr);
    if (r < 0) {
      break;
    }
    if (r == 0) {
      sd_bus_wait(raw, 1000000);
    }
    const auto now = std::chrono::steady_clock::now();
    if (!state.paired || !state.address) {
      continue;
    }
    if ((!transport || !transport->connected()) && now >= next_connection_attempt) {
      try {
        ensure_connected();
        state = controller->refresh(state);
        reconnect_delay = std::chrono::seconds(1);
        next_poll = now + std::chrono::seconds(15);
        emit_status_changed();
      } catch (const std::exception& exception) {
        state.connection = "disconnected";
        state.last_error = exception.what();
        controller.reset();
        transport.reset();
        next_connection_attempt = now + reconnect_delay;
        reconnect_delay = std::min(reconnect_delay * 2, std::chrono::seconds(60));
        emit_status_changed();
      }
    } else if (transport && transport->connected() && now >= next_poll) {
      try {
        state = controller->refresh(state);
        next_poll = now + std::chrono::seconds(15);
        emit_status_changed();
      } catch (const std::exception& exception) {
        state.connection = "disconnected";
        state.last_error = exception.what();
        controller.reset();
        transport.reset();
        next_connection_attempt = now + reconnect_delay;
        emit_status_changed();
      }
    }
  }
  service_bus = nullptr;
  controller.reset();
  transport.reset();
  sd_bus_slot_unref(slot);
  sd_bus_unref(raw);
  return r < 0 ? 1 : 0;
}
