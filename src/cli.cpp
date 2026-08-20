#include <systemd/sd-bus.h>

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "madoka/protocol.hpp"

static bool json = false;
static int fail(int code, const std::string& ec, const std::string& msg) {
  if (json) {
    std::cerr << "{\"ok\":false,\"error\":{\"code\":\"" << ec << "\",\"message\":\"" << msg
              << "\"}}\n";
  } else {
    std::cerr << "madokactl: " << msg << "\n";
  }
  return code;
}
static void usage() {
  std::cout
      << "Usage: madokactl [--json] scan [--timeout SECONDS]\n       madokactl [--json] pair "
         "ADDRESS [--yes]\n       madokactl [--json] unpair\n       madokactl [--json] status "
         "[--refresh]\n       madokactl [--json] power on|off\n       madokactl [--json] "
         "temperature CELSIUS\n       madokactl [--json] mode fan|dry|auto|cool|heat|ventilation\n";
}
static int map_error(const sd_bus_error& e) {
  std::string n = e.name ? e.name : "";
  if (n.find("PermissionDenied") != std::string::npos) {
    return 6;
  }
  if (n.find("NotPaired") != std::string::npos) {
    return 3;
  }
  if (n.find("Unavailable") != std::string::npos || n.find("Timeout") != std::string::npos) {
    return 4;
  }
  return 5;
}
int main(int argc, char** argv) {
  std::vector<std::string> a(argv + 1, argv + argc);
  for (auto it = a.begin(); it != a.end();) {
    if (*it == "--json") {
      json = true;
      it = a.erase(it);
    } else {
      ++it;
    }
  }
  if (a.size() == 1 && a[0] == "--version") {
    std::cout << "madokactl 0.1.0\n";
    return 0;
  }
  if (a.empty() || a[0] == "--help") {
    usage();
    return a.empty() ? 2 : 0;
  }
  std::string method, sig;
  int b = 0;
  uint32_t u = 10;
  double d = 0;
  const char* s = nullptr;
  bool confirm = false;
  if (a[0] == "scan") {
    method = "Scan";
    sig = "u";
    if (a.size() == 3 && a[1] == "--timeout") {
      char* e = nullptr;
      auto x = strtoul(a[2].c_str(), &e, 10);
      if (!e || *e || x < 1 || x > 300) {
        return fail(2, "invalid_arguments", "timeout must be 1..300 seconds");
      }
      u = x;
    } else if (a.size() != 1) {
      return fail(2, "invalid_arguments", "invalid scan arguments");
    }
  } else if (a[0] == "status") {
    method = "GetStatus";
    sig = "b";
    b = a.size() == 2 && a[1] == "--refresh";
    if (a.size() > 2 || (a.size() == 2 && !b)) {
      return fail(2, "invalid_arguments", "invalid status arguments");
    }
  } else if (a[0] == "pair") {
    if (a.size() < 2 || a.size() > 3 || (a.size() == 3 && a[2] != "--yes")) {
      return fail(2, "invalid_arguments", "pair requires ADDRESS [--yes]");
    }
    confirm = a.size() == 3;
    if (!confirm) {
      std::cout << "Pair with " << a[1] << "? Confirm the code on the Madoka too [y/N] ";
      std::string x;
      std::getline(std::cin, x);
      if (x != "y" && x != "Y" && x != "yes") {
        return fail(2, "cancelled", "pairing cancelled");
      }
    }
    method = "Pair";
    sig = "s";
    s = a[1].c_str();
  } else if (a[0] == "unpair") {
    if (a.size() != 1) {
      return fail(2, "invalid_arguments", "unpair takes no arguments");
    }
    method = "Unpair";
  } else if (a[0] == "power") {
    if (a.size() != 2 || (a[1] != "on" && a[1] != "off")) {
      return fail(2, "invalid_arguments", "power must be on or off");
    }
    method = "SetPower";
    sig = "b";
    b = a[1] == "on";
  } else if (a[0] == "temperature") {
    if (a.size() != 2) {
      return fail(2, "invalid_arguments", "temperature requires CELSIUS");
    }
    char* e = nullptr;
    d = strtod(a[1].c_str(), &e);
    if (!e || *e || !std::isfinite(d)) {
      return fail(2, "invalid_arguments", "temperature must be finite");
    }
    method = "SetTargetTemperature";
    sig = "d";
  } else if (a[0] == "mode") {
    if (a.size() != 2 || !madoka::parse_mode(a[1].c_str())) {
      return fail(2, "invalid_arguments", "invalid operation mode");
    }
    method = "SetOperationMode";
    sig = "s";
    s = a[1].c_str();
  } else {
    return fail(2, "invalid_arguments", "unknown command");
  }
  sd_bus* bus = nullptr;
  sd_bus_error err = SD_BUS_ERROR_NULL;
  sd_bus_message* reply = nullptr;
  int r = sd_bus_default_system(&bus);
  if (r >= 0) {
    if (sig == "u") {
      r = sd_bus_call_method(bus, "org.madoka.Bridge1", "/org/madoka/Bridge1", "org.madoka.Bridge1",
                             method.c_str(), &err, &reply, "u", u);
    } else if (sig == "b") {
      r = sd_bus_call_method(bus, "org.madoka.Bridge1", "/org/madoka/Bridge1", "org.madoka.Bridge1",
                             method.c_str(), &err, &reply, "b", b);
    } else if (sig == "d") {
      r = sd_bus_call_method(bus, "org.madoka.Bridge1", "/org/madoka/Bridge1", "org.madoka.Bridge1",
                             method.c_str(), &err, &reply, "d", d);
    } else if (sig == "s") {
      r = sd_bus_call_method(bus, "org.madoka.Bridge1", "/org/madoka/Bridge1", "org.madoka.Bridge1",
                             method.c_str(), &err, &reply, "s", s);
    } else {
      r = sd_bus_call_method(bus, "org.madoka.Bridge1", "/org/madoka/Bridge1", "org.madoka.Bridge1",
                             method.c_str(), &err, &reply, "");
    }
  }
  if (r < 0) {
    int code = err.name ? map_error(err) : 4;
    std::string msg = err.message ? err.message : strerror(-r);
    sd_bus_error_free(&err);
    sd_bus_message_unref(reply);
    sd_bus_unref(bus);
    return fail(code,
                code == 6   ? "permission_denied"
                : code == 3 ? "not_paired"
                : code == 4 ? "unavailable"
                            : "device_rejected",
                msg);
  }
  if (json) {
    std::cout << "{\"ok\":true}\n";
  } else {
    std::cout << "OK\n";
  }
  sd_bus_message_unref(reply);
  sd_bus_unref(bus);
  return 0;
}
