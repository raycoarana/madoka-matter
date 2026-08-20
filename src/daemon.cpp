#include <systemd/sd-bus.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>

#include "madoka/state.hpp"

using madoka::Status;
static std::atomic_bool running{true};
static Status state;
static constexpr const char* kStateFile = "/var/lib/madoka-bridge/device";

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
static int authorize(sd_bus_message* m, sd_bus_error* e) {
  sd_bus_creds* creds = nullptr;
  int r = sd_bus_query_sender_creds(m, SD_BUS_CREDS_EUID, &creds);
  uid_t uid = static_cast<uid_t>(-1);
  if (r >= 0) {
    r = sd_bus_creds_get_euid(creds, &uid);
  }
  sd_bus_creds_unref(creds);
  if (r < 0 || uid != 0) {
    return sd_bus_error_set_const(e, "org.madoka.Bridge1.PermissionDenied",
                                  "root privileges required");
  }
  return 0;
}
static int get_status(sd_bus_message* m, void*, sd_bus_error*) {
  int refresh = 0;
  sd_bus_message_read(m, "b", &refresh);
  (void)refresh;
  return reply_status(m);
}
static int scan(sd_bus_message* m, void*, sd_bus_error*) {
  uint32_t timeout = 0;
  int r = sd_bus_message_read(m, "u", &timeout);
  (void)timeout;
  if (r < 0) {
    return r;
  }
  sd_bus_message* reply = nullptr;
  r = sd_bus_message_new_method_return(m, &reply);
  if (r >= 0) {
    r = sd_bus_message_open_container(reply, 'a', "a{sv}");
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
  state.paired = true;
  state.address = addr;
  state.connection = "disconnected";
  std::ofstream(kStateFile) << addr << '\n';
  return sd_bus_reply_method_return(m, "");
}
static int unpair(sd_bus_message* m, void*, sd_bus_error* e) {
  int r = authorize(m, e);
  if (r < 0) {
    return r;
  }
  state = Status{};
  ::unlink(kStateFile);
  return sd_bus_reply_method_return(m, "");
}
static int unavailable(sd_bus_message* m, void*, sd_bus_error* e) {
  int r = authorize(m, e);
  if (r < 0) {
    return r;
  }
  if (!state.paired) {
    return sd_bus_error_set_const(e, "org.madoka.Bridge1.NotPaired", "no Madoka is paired");
  }
  return sd_bus_error_set_const(e, "org.madoka.Bridge1.Unavailable",
                                "Bluetooth transport is unavailable");
}
static const sd_bus_vtable vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Scan", "u", "aa{sv}", scan, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Pair", "s", "", pair_device, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Unpair", "", "", unpair, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetStatus", "b", "a{sv}", get_status, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SetPower", "b", "a{sv}", unavailable, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SetTargetTemperature", "d", "a{sv}", unavailable, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SetOperationMode", "s", "a{sv}", unavailable, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("StatusChanged", "a{sv}", 0),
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
  while (running) {
    r = sd_bus_process(raw, nullptr);
    if (r < 0) {
      break;
    }
    if (r == 0) {
      sd_bus_wait(raw, 1000000);
    }
  }
  sd_bus_slot_unref(slot);
  sd_bus_unref(raw);
  return r < 0 ? 1 : 0;
}
