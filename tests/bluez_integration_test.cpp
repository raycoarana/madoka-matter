#include <systemd/sd-bus.h>

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "madoka/bluez.hpp"

namespace {
constexpr const char* kAdapterPath = "/org/bluez/hci0";
constexpr const char* kDevicePath = "/org/bluez/hci0/dev_AA_BB_CC_DD_EE_FF";
constexpr const char* kOtherDevicePath = "/org/bluez/hci0/dev_11_22_33_44_55_66";
constexpr const char* kWrongDevicePath = "/org/bluez/hci0/dev_00_00_00_00_00_00";
constexpr const char* kNotifyPath = "/org/bluez/hci0/dev_AA_BB_CC_DD_EE_FF/service0010/char0011";
constexpr const char* kWritePath = "/org/bluez/hci0/dev_AA_BB_CC_DD_EE_FF/service0010/char0012";
constexpr const char* kServiceUuid = "2141e110-213a-11e6-b67b-9e71128cae77";
constexpr const char* kNotifyUuid = "2141e111-213a-11e6-b67b-9e71128cae77";
constexpr const char* kWriteUuid = "2141e112-213a-11e6-b67b-9e71128cae77";

void check(int result, const char* operation) {
  if (result < 0) {
    throw std::runtime_error(std::string(operation) + ": " + std::strerror(-result));
  }
}

class FakeBluez {
 public:
  FakeBluez() {
    const char* address = std::getenv("DBUS_SYSTEM_BUS_ADDRESS");
    if (!address) {
      throw std::runtime_error("DBUS_SYSTEM_BUS_ADDRESS is missing");
    }
    check(sd_bus_new(&bus_), "create fake BlueZ bus");
    check(sd_bus_set_address(bus_, address), "set fake BlueZ bus address");
    check(sd_bus_set_bus_client(bus_, 1), "configure fake BlueZ bus");
    check(sd_bus_start(bus_), "start fake BlueZ bus");
    check(sd_bus_request_name(bus_, "org.bluez", 0), "claim org.bluez");
    install_objects();
    thread_ = std::thread([this] {
      while (running_) {
        int result = 0;
        while ((result = sd_bus_process(bus_, nullptr)) > 0) {
        }
        if (result < 0) {
          server_error_ = result;
          return;
        }
        sd_bus_wait(bus_, 50000);
      }
    });
  }

  ~FakeBluez() {
    running_ = false;
    if (thread_.joinable()) {
      thread_.join();
    }
    for (auto* slot : slots_) {
      sd_bus_slot_unref(slot);
    }
    sd_bus_unref(bus_);
  }

  bool agent_registered() const {
    return agent_registered_;
  }
  bool wrong_device_rejected() const {
    return wrong_device_rejected_;
  }
  bool paired() const {
    return paired_;
  }
  uint32_t pairing_code() const {
    return pairing_code_;
  }
  bool removed() const {
    return removed_;
  }
  int transactions() const {
    return transactions_;
  }
  void suppress_next_response() {
    suppress_response_ = true;
  }
  void reject_next_pairing() {
    reject_pairing_ = true;
  }

 private:
  static int add_string_property(sd_bus_message* message, const char* key, const char* value) {
    int result = sd_bus_message_open_container(message, 'e', "sv");
    if (result >= 0) {
      result = sd_bus_message_append(message, "s", key);
    }
    if (result >= 0) {
      result = sd_bus_message_open_container(message, 'v', "s");
    }
    if (result >= 0) {
      result = sd_bus_message_append(message, "s", value);
    }
    if (result >= 0) {
      result = sd_bus_message_close_container(message);
    }
    if (result >= 0) {
      result = sd_bus_message_close_container(message);
    }
    return result;
  }

  static int add_bool_property(sd_bus_message* message, const char* key, bool value) {
    int result = sd_bus_message_open_container(message, 'e', "sv");
    if (result >= 0) {
      result = sd_bus_message_append(message, "s", key);
    }
    if (result >= 0) {
      result = sd_bus_message_open_container(message, 'v', "b");
    }
    if (result >= 0) {
      result = sd_bus_message_append(message, "b", value);
    }
    if (result >= 0) {
      result = sd_bus_message_close_container(message);
    }
    if (result >= 0) {
      result = sd_bus_message_close_container(message);
    }
    return result;
  }

  static int add_int16_property(sd_bus_message* message, const char* key, int16_t value) {
    int result = sd_bus_message_open_container(message, 'e', "sv");
    if (result >= 0) {
      result = sd_bus_message_append(message, "s", key);
    }
    if (result >= 0) {
      result = sd_bus_message_open_container(message, 'v', "n");
    }
    if (result >= 0) {
      result = sd_bus_message_append(message, "n", value);
    }
    if (result >= 0) {
      result = sd_bus_message_close_container(message);
    }
    if (result >= 0) {
      result = sd_bus_message_close_container(message);
    }
    return result;
  }

  static int add_uuids(sd_bus_message* message, bool madoka) {
    int result = sd_bus_message_open_container(message, 'e', "sv");
    if (result >= 0) {
      result = sd_bus_message_append(message, "s", "UUIDs");
    }
    if (result >= 0) {
      result = sd_bus_message_open_container(message, 'v', "as");
    }
    if (result >= 0) {
      result = sd_bus_message_open_container(message, 'a', "s");
    }
    if (result >= 0) {
      result = sd_bus_message_append(message, "s", madoka ? kServiceUuid : "0000180f-0000");
    }
    for (int index = 0; index < 3 && result >= 0; ++index) {
      result = sd_bus_message_close_container(message);
    }
    return result;
  }

  static int add_manufacturer(sd_bus_message* message, bool madoka) {
    const uint8_t data[] = {static_cast<uint8_t>(madoka ? 0xe0 : 0x01), 0x00};
    int result = sd_bus_message_open_container(message, 'e', "sv");
    if (result >= 0) {
      result = sd_bus_message_append(message, "s", "ManufacturerData");
    }
    if (result >= 0) {
      result = sd_bus_message_open_container(message, 'v', "a{qv}");
    }
    if (result >= 0) {
      result = sd_bus_message_open_container(message, 'a', "{qv}");
    }
    if (result >= 0) {
      result = sd_bus_message_open_container(message, 'e', "qv");
    }
    if (result >= 0) {
      result = sd_bus_message_append(message, "q", 0x0093);
    }
    if (result >= 0) {
      result = sd_bus_message_open_container(message, 'v', "ay");
    }
    if (result >= 0) {
      result = sd_bus_message_append_array(message, 'y', data, sizeof(data));
    }
    for (int index = 0; index < 5 && result >= 0; ++index) {
      result = sd_bus_message_close_container(message);
    }
    return result;
  }

  int add_interface(sd_bus_message* message, const char* interface) const {
    int result = sd_bus_message_open_container(message, 'e', "sa{sv}");
    if (result >= 0) {
      result = sd_bus_message_append(message, "s", interface);
    }
    if (result >= 0) {
      result = sd_bus_message_open_container(message, 'a', "{sv}");
    }
    return result;
  }

  int add_device(sd_bus_message* message, const char* path, const char* address,
                 bool madoka) const {
    int result = sd_bus_message_open_container(message, 'e', "oa{sa{sv}}");
    if (result >= 0) {
      result = sd_bus_message_append(message, "o", path);
    }
    if (result >= 0) {
      result = sd_bus_message_open_container(message, 'a', "{sa{sv}}");
    }
    if (result >= 0) {
      result = add_interface(message, "org.bluez.Device1");
    }
    if (result >= 0) {
      result = add_string_property(message, "Address", address);
    }
    if (result >= 0) {
      result = add_string_property(message, "Name", madoka ? "AHWL" : "Other");
    }
    if (result >= 0) {
      result = add_int16_property(message, "RSSI", madoka ? -42 : -70);
    }
    if (result >= 0) {
      result = add_int16_property(message, "TxPower", 4);
    }
    if (result >= 0) {
      result = add_bool_property(message, "Paired", madoka && paired_);
    }
    if (result >= 0) {
      result = add_bool_property(message, "Connected", madoka && connected_);
    }
    if (result >= 0) {
      result = add_bool_property(message, "ServicesResolved", madoka && connected_);
    }
    if (result >= 0) {
      result = add_uuids(message, true);
    }
    if (result >= 0) {
      result = add_manufacturer(message, madoka);
    }
    for (int index = 0; index < 4 && result >= 0; ++index) {
      result = sd_bus_message_close_container(message);
    }
    return result;
  }

  int add_characteristic(sd_bus_message* message, const char* path, const char* uuid) const {
    int result = sd_bus_message_open_container(message, 'e', "oa{sa{sv}}");
    if (result >= 0) {
      result = sd_bus_message_append(message, "o", path);
    }
    if (result >= 0) {
      result = sd_bus_message_open_container(message, 'a', "{sa{sv}}");
    }
    if (result >= 0) {
      result = add_interface(message, "org.bluez.GattCharacteristic1");
    }
    if (result >= 0) {
      result = add_string_property(message, "UUID", uuid);
    }
    for (int index = 0; index < 4 && result >= 0; ++index) {
      result = sd_bus_message_close_container(message);
    }
    return result;
  }

  static int get_managed_objects(sd_bus_message* call, void* userdata, sd_bus_error*) {
    auto* self = static_cast<FakeBluez*>(userdata);
    sd_bus_message* reply = nullptr;
    int result = sd_bus_message_new_method_return(call, &reply);
    if (result >= 0) {
      result = sd_bus_message_open_container(reply, 'a', "{oa{sa{sv}}}");
    }
    if (result >= 0) {
      result = sd_bus_message_open_container(reply, 'e', "oa{sa{sv}}");
    }
    if (result >= 0) {
      result = sd_bus_message_append(reply, "o", kAdapterPath);
    }
    if (result >= 0) {
      result = sd_bus_message_open_container(reply, 'a', "{sa{sv}}");
    }
    if (result >= 0) {
      result = self->add_interface(reply, "org.bluez.Adapter1");
    }
    for (int index = 0; index < 4 && result >= 0; ++index) {
      result = sd_bus_message_close_container(reply);
    }
    if (result >= 0) {
      result = self->add_device(reply, kDevicePath, "AA:BB:CC:DD:EE:FF", true);
    }
    if (result >= 0) {
      result = self->add_device(reply, kOtherDevicePath, "11:22:33:44:55:66", false);
    }
    if (result >= 0) {
      result = self->add_characteristic(reply, kNotifyPath, kNotifyUuid);
    }
    if (result >= 0) {
      result = self->add_characteristic(reply, kWritePath, kWriteUuid);
    }
    if (result >= 0) {
      result = sd_bus_message_close_container(reply);
    }
    if (result >= 0) {
      result = sd_bus_send(nullptr, reply, nullptr);
    }
    sd_bus_message_unref(reply);
    return result;
  }

  static int object_manager_filter(sd_bus_message* message, void* userdata, sd_bus_error* error) {
    if (sd_bus_message_is_method_call(message, "org.freedesktop.DBus.ObjectManager",
                                      "GetManagedObjects") > 0 &&
        std::strcmp(sd_bus_message_get_path(message), "/") == 0) {
      return get_managed_objects(message, userdata, error);
    }
    if (sd_bus_message_is_method_call(message, "org.freedesktop.DBus.Properties", "Get") > 0 &&
        std::strcmp(sd_bus_message_get_path(message), kDevicePath) == 0) {
      return get_property(message, userdata, error);
    }
    return 0;
  }

  static int no_args(sd_bus_message* call, void*, sd_bus_error*) {
    return sd_bus_reply_method_return(call, "");
  }

  static int pairing_code_signal(sd_bus_message* message, void* userdata, sd_bus_error*) {
    auto* self = static_cast<FakeBluez*>(userdata);
    const char* address = nullptr;
    uint32_t passkey = 0;
    if (sd_bus_message_read(message, "su", &address, &passkey) >= 0 && address &&
        std::strcmp(address, "AA:BB:CC:DD:EE:FF") == 0) {
      self->pairing_code_ = passkey;
    }
    return 0;
  }

  static int get_property(sd_bus_message* call, void* userdata, sd_bus_error* error) {
    auto* self = static_cast<FakeBluez*>(userdata);
    const char* interface = nullptr;
    const char* property = nullptr;
    int result = sd_bus_message_read(call, "ss", &interface, &property);
    if (result < 0) {
      return result;
    }
    if (!interface || std::strcmp(interface, "org.bluez.Device1") != 0) {
      return sd_bus_error_set_const(error, "org.freedesktop.DBus.Error.InvalidArgs",
                                    "unsupported interface");
    }
    const bool value =
        property && std::strcmp(property, "Paired") == 0             ? self->paired_.load()
        : property && std::strcmp(property, "Connected") == 0        ? self->connected_.load()
        : property && std::strcmp(property, "ServicesResolved") == 0 ? self->connected_.load()
                                                                     : false;
    sd_bus_message* reply = nullptr;
    result = sd_bus_message_new_method_return(call, &reply);
    if (result >= 0) {
      result = sd_bus_message_open_container(reply, 'v', "b");
    }
    if (result >= 0) {
      result = sd_bus_message_append(reply, "b", value);
    }
    if (result >= 0) {
      result = sd_bus_message_close_container(reply);
    }
    if (result >= 0) {
      result = sd_bus_send(nullptr, reply, nullptr);
    }
    sd_bus_message_unref(reply);
    return result;
  }

  static int register_agent(sd_bus_message* call, void* userdata, sd_bus_error*) {
    auto* self = static_cast<FakeBluez*>(userdata);
    const char* path = nullptr;
    const char* capability = nullptr;
    sd_bus_message_read(call, "os", &path, &capability);
    self->agent_owner_ = sd_bus_message_get_sender(call);
    self->agent_path_ = path ? path : "";
    self->agent_registered_ = true;
    return sd_bus_reply_method_return(call, "");
  }

  static int unregister_agent(sd_bus_message* call, void* userdata, sd_bus_error*) {
    auto* self = static_cast<FakeBluez*>(userdata);
    self->agent_registered_ = false;
    self->agent_owner_.clear();
    self->agent_path_.clear();
    return sd_bus_reply_method_return(call, "");
  }

  static int pair_device(sd_bus_message* call, void* userdata, sd_bus_error* error) {
    auto* self = static_cast<FakeBluez*>(userdata);
    if (!self->agent_registered_) {
      return sd_bus_error_set_const(error, "org.bluez.Error.Rejected", "agent not registered");
    }
    sd_bus_error agent_error = SD_BUS_ERROR_NULL;
    sd_bus_message* reply = nullptr;
    int result = sd_bus_call_method(
        self->bus_, self->agent_owner_.c_str(), self->agent_path_.c_str(), "org.bluez.Agent1",
        "RequestAuthorization", &agent_error, &reply, "o", kWrongDevicePath);
    self->wrong_device_rejected_ = result < 0;
    sd_bus_error_free(&agent_error);
    sd_bus_message_unref(reply);
    reply = nullptr;
    result = sd_bus_call_method(self->bus_, self->agent_owner_.c_str(), self->agent_path_.c_str(),
                                "org.bluez.Agent1", "RequestConfirmation", &agent_error, &reply,
                                "ou", kDevicePath, 123456U);
    sd_bus_error_free(&agent_error);
    sd_bus_message_unref(reply);
    if (result < 0) {
      return sd_bus_error_set_const(error, "org.bluez.Error.Rejected", "confirmation rejected");
    }
    if (self->reject_pairing_.exchange(false)) {
      return sd_bus_error_set_const(error, "org.bluez.Error.Rejected", "simulated rejection");
    }
    self->paired_ = true;
    return sd_bus_reply_method_return(call, "");
  }

  static int connect_device(sd_bus_message* call, void* userdata, sd_bus_error*) {
    static_cast<FakeBluez*>(userdata)->connected_ = true;
    return sd_bus_reply_method_return(call, "");
  }

  static int disconnect_device(sd_bus_message* call, void* userdata, sd_bus_error*) {
    static_cast<FakeBluez*>(userdata)->connected_ = false;
    return sd_bus_reply_method_return(call, "");
  }

  static int remove_device(sd_bus_message* call, void* userdata, sd_bus_error*) {
    auto* self = static_cast<FakeBluez*>(userdata);
    const char* path = nullptr;
    sd_bus_message_read(call, "o", &path);
    if (path && std::strcmp(path, kDevicePath) == 0) {
      self->removed_ = true;
      self->paired_ = false;
    }
    return sd_bus_reply_method_return(call, "");
  }

  void emit_value(const std::vector<uint8_t>& value) {
    sd_bus_message* signal = nullptr;
    check(sd_bus_message_new_signal(bus_, &signal, kNotifyPath, "org.freedesktop.DBus.Properties",
                                    "PropertiesChanged"),
          "create notification");
    check(sd_bus_message_append(signal, "s", "org.bluez.GattCharacteristic1"),
          "append notification interface");
    check(sd_bus_message_open_container(signal, 'a', "{sv}"), "open changed properties");
    check(sd_bus_message_open_container(signal, 'e', "sv"), "open value property");
    check(sd_bus_message_append(signal, "s", "Value"), "append value property name");
    check(sd_bus_message_open_container(signal, 'v', "ay"), "open value variant");
    check(sd_bus_message_append_array(signal, 'y', value.data(), value.size()),
          "append notification value");
    check(sd_bus_message_close_container(signal), "close value variant");
    check(sd_bus_message_close_container(signal), "close value property");
    check(sd_bus_message_close_container(signal), "close changed properties");
    check(sd_bus_message_open_container(signal, 'a', "s"), "open invalidated properties");
    check(sd_bus_message_close_container(signal), "close invalidated properties");
    check(sd_bus_send(bus_, signal, nullptr), "send notification");
    sd_bus_message_unref(signal);
  }

  static int write_value(sd_bus_message* call, void* userdata, sd_bus_error*) {
    auto* self = static_cast<FakeBluez*>(userdata);
    const void* bytes = nullptr;
    size_t size = 0;
    int result = sd_bus_message_read_array(call, 'y', &bytes, &size);
    if (result < 0) {
      return result;
    }
    const auto* begin = static_cast<const uint8_t*>(bytes);
    auto complete = self->requests_.push(std::vector<uint8_t>(begin, begin + size));
    if (complete) {
      ++self->transactions_;
      const uint16_t function = static_cast<uint16_t>((*complete)[2] << 8 | (*complete)[3]);
      madoka::Arguments values;
      if (function == madoka::kGetPower) {
        values[0x20] = {static_cast<uint8_t>(self->power_)};
        values[0x90] = std::vector<uint8_t>(30, 0x5a);
      } else if (function == madoka::kSetPower) {
        const auto parsed = madoka::parse_response(*complete, function);
        self->power_ = parsed.values.at(0x20).at(0) != 0;
        values = parsed.values;
      }
      if (self->suppress_response_.exchange(false)) {
        return sd_bus_reply_method_return(call, "");
      }
      auto chunks = madoka::fragment(madoka::request(function, values));
      for (auto iterator = chunks.rbegin(); iterator != chunks.rend(); ++iterator) {
        self->emit_value(*iterator);
      }
    }
    return sd_bus_reply_method_return(call, "");
  }

  void add_slot(const char* path, const char* interface, const sd_bus_vtable* vtable) {
    sd_bus_slot* slot = nullptr;
    const int result = sd_bus_add_object_vtable(bus_, &slot, path, interface, vtable, this);
    if (result < 0) {
      throw std::runtime_error(std::string("add fake BlueZ object ") + path + " " + interface +
                               ": " + std::strerror(-result));
    }
    slots_.push_back(slot);
  }

  void install_objects() {
    static const sd_bus_vtable adapter[] = {
        SD_BUS_VTABLE_START(0),
        SD_BUS_METHOD("SetDiscoveryFilter", "a{sv}", "", no_args, SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_METHOD("StartDiscovery", "", "", no_args, SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_METHOD("StopDiscovery", "", "", no_args, SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_METHOD("RemoveDevice", "o", "", remove_device, SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_VTABLE_END};
    static const sd_bus_vtable device[] = {
        SD_BUS_VTABLE_START(0),
        SD_BUS_METHOD("Pair", "", "", pair_device, SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_METHOD("Connect", "", "", connect_device, SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_METHOD("Disconnect", "", "", disconnect_device, SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_VTABLE_END};
    static const sd_bus_vtable characteristic[] = {
        SD_BUS_VTABLE_START(0),
        SD_BUS_METHOD("StartNotify", "", "", no_args, SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_METHOD("StopNotify", "", "", no_args, SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_METHOD("WriteValue", "aya{sv}", "", write_value, SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_VTABLE_END};
    static const sd_bus_vtable agent_manager[] = {
        SD_BUS_VTABLE_START(0),
        SD_BUS_METHOD("RegisterAgent", "os", "", register_agent, SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_METHOD("UnregisterAgent", "o", "", unregister_agent, SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_VTABLE_END};
    sd_bus_slot* object_manager_slot = nullptr;
    check(sd_bus_add_filter(bus_, &object_manager_slot, object_manager_filter, this),
          "add fake BlueZ object manager filter");
    slots_.push_back(object_manager_slot);
    sd_bus_slot* pairing_code_slot = nullptr;
    check(sd_bus_match_signal(bus_, &pairing_code_slot, nullptr, "/org/madoka/Bridge1",
                              "org.madoka.Bridge1", "PairingCode", pairing_code_signal, this),
          "subscribe to fake pairing code");
    slots_.push_back(pairing_code_slot);
    add_slot(kAdapterPath, "org.bluez.Adapter1", adapter);
    add_slot(kDevicePath, "org.bluez.Device1", device);
    add_slot(kNotifyPath, "org.bluez.GattCharacteristic1", characteristic);
    add_slot(kWritePath, "org.bluez.GattCharacteristic1", characteristic);
    add_slot("/org/bluez", "org.bluez.AgentManager1", agent_manager);
  }

  sd_bus* bus_ = nullptr;
  std::vector<sd_bus_slot*> slots_;
  std::thread thread_;
  std::atomic_bool running_{true};
  std::atomic_int server_error_{0};
  std::atomic_bool paired_{false};
  std::atomic_bool connected_{false};
  std::atomic_bool removed_{false};
  std::atomic_bool agent_registered_{false};
  std::atomic_bool wrong_device_rejected_{false};
  std::atomic_bool suppress_response_{false};
  std::atomic_bool reject_pairing_{false};
  std::atomic_bool power_{false};
  std::atomic_uint32_t pairing_code_{0};
  std::atomic_int transactions_{0};
  std::string agent_owner_;
  std::string agent_path_;
  madoka::Reassembler requests_;
};
}  // namespace

int main() {
  FakeBluez fake;
  madoka::BluezTransport transport(std::chrono::milliseconds(300));

  std::cerr << "integration: scan\n";
  const auto devices = transport.scan(std::chrono::seconds(1));
  assert(devices.size() == 1);
  assert(devices[0].address == "AA:BB:CC:DD:EE:FF");
  assert(devices[0].name == "AHWL");
  assert(devices[0].rssi == -42);

  std::cerr << "integration: rejected pair cleanup\n";
  fake.reject_next_pairing();
  bool pairing_rejected = false;
  try {
    transport.pair("AA:BB:CC:DD:EE:FF");
  } catch (const std::runtime_error&) {
    pairing_rejected = true;
  }
  assert(pairing_rejected);
  assert(!fake.agent_registered());
  assert(!fake.paired());

  std::cerr << "integration: pair\n";
  transport.pair("AA:BB:CC:DD:EE:FF");
  assert(fake.paired());
  assert(fake.pairing_code() == 123456);
  assert(fake.wrong_device_rejected());
  assert(!fake.agent_registered());

  std::cerr << "integration: connect\n";
  transport.select("AA:BB:CC:DD:EE:FF");
  transport.connect();
  assert(transport.connected());
  std::cerr << "integration: transact\n";
  auto response = transport.transact(madoka::kGetPower);
  assert(response.values.at(0x20).at(0) == 0);
  response = transport.transact(madoka::kSetPower, {{0x20, {1}}});
  assert(response.values.at(0x20).at(0) == 1);
  response = transport.transact(madoka::kGetPower);
  assert(response.values.at(0x20).at(0) == 1);
  assert(fake.transactions() == 3);

  std::cerr << "integration: concurrent serialization\n";
  std::atomic_int completed{0};
  std::thread first([&] {
    if (transport.transact(madoka::kGetPower).values.at(0x20).at(0) == 1) {
      ++completed;
    }
  });
  std::thread second([&] {
    if (transport.transact(madoka::kGetPower).values.at(0x20).at(0) == 1) {
      ++completed;
    }
  });
  first.join();
  second.join();
  assert(completed == 2);
  assert(fake.transactions() == 5);

  std::cerr << "integration: timeout recovery\n";
  fake.suppress_next_response();
  bool timed_out = false;
  try {
    transport.transact(madoka::kGetPower);
  } catch (const std::runtime_error& error) {
    timed_out = std::string(error.what()).find("timed out") != std::string::npos;
  }
  assert(timed_out);
  response = transport.transact(madoka::kGetPower);
  assert(response.values.at(0x20).at(0) == 1);

  std::cerr << "integration: reconnect\n";
  transport.disconnect();
  assert(!transport.connected());
  transport.connect();
  assert(transport.connected());
  std::cerr << "integration: unpair\n";
  transport.unpair("AA:BB:CC:DD:EE:FF");
  assert(fake.removed());
  assert(!fake.paired());
  std::cout << "BlueZ integration tests passed\n";
}
