#include "madoka/bluez.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <thread>

namespace madoka {
namespace {
constexpr const char* kBluez = "org.bluez";
constexpr const char* kObjectManager = "org.freedesktop.DBus.ObjectManager";
constexpr const char* kProperties = "org.freedesktop.DBus.Properties";
constexpr const char* kAdapter = "org.bluez.Adapter1";
constexpr const char* kDevice = "org.bluez.Device1";
constexpr const char* kCharacteristic = "org.bluez.GattCharacteristic1";
constexpr const char* kAgentManager = "org.bluez.AgentManager1";
constexpr const char* kAgent = "org.bluez.Agent1";
constexpr const char* kAgentPath = "/org/madoka/Bridge1/agent";
constexpr const char* kServiceUuid = "2141e110-213a-11e6-b67b-9e71128cae77";
constexpr const char* kNotifyUuid = "2141e111-213a-11e6-b67b-9e71128cae77";
constexpr const char* kWriteUuid = "2141e112-213a-11e6-b67b-9e71128cae77";

std::runtime_error bus_error(const std::string& operation, int result, const sd_bus_error& error) {
  const char* detail = error.message ? error.message : std::strerror(-result);
  return std::runtime_error(operation + ": " + detail);
}

std::string lowercase(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
    return static_cast<char>(std::tolower(character));
  });
  return value;
}

bool address_equal(const std::string& left, const std::string& right) {
  return lowercase(left) == lowercase(right);
}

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

struct Message {
  sd_bus_message* value = nullptr;
  ~Message() {
    sd_bus_message_unref(value);
  }
};

struct Error {
  sd_bus_error value = SD_BUS_ERROR_NULL;
  ~Error() {
    sd_bus_error_free(&value);
  }
};
}  // namespace

struct BluezTransport::ManagedObjects {
  struct Characteristic {
    std::string path;
    std::string uuid;
  };
  std::vector<std::string> adapters;
  std::vector<DiscoveredDevice> devices;
  std::vector<Characteristic> characteristics;
};

BluezTransport::BluezTransport(std::chrono::milliseconds request_timeout)
    : request_timeout_(request_timeout), reassembler_(request_timeout) {
  open_bus();
}

BluezTransport::~BluezTransport() {
  stop_agent();
  disconnect();
  sd_bus_unref(bus_);
}

void BluezTransport::open_bus() {
  if (bus_) {
    return;
  }
  const int result = sd_bus_open_system(&bus_);
  if (result < 0) {
    throw std::runtime_error(std::string("open system bus: ") + std::strerror(-result));
  }
}

BluezTransport::ManagedObjects BluezTransport::managed_objects() {
  Error error;
  Message reply;
  int result = sd_bus_call_method(bus_, kBluez, "/", kObjectManager, "GetManagedObjects",
                                  &error.value, &reply.value, "");
  if (result < 0) {
    throw bus_error("enumerate BlueZ objects", result, error.value);
  }

  ManagedObjects objects;
  result = sd_bus_message_enter_container(reply.value, 'a', "{oa{sa{sv}}}");
  if (result < 0) {
    throw bus_error("parse BlueZ objects", result, error.value);
  }
  while ((result = sd_bus_message_enter_container(reply.value, 'e', "oa{sa{sv}}")) > 0) {
    const char* raw_path = nullptr;
    if ((result = sd_bus_message_read(reply.value, "o", &raw_path)) < 0 ||
        (result = sd_bus_message_enter_container(reply.value, 'a', "{sa{sv}}")) < 0) {
      throw bus_error("parse BlueZ object", result, error.value);
    }
    const std::string path = raw_path ? raw_path : "";
    DiscoveredDevice device;
    device.path = path;
    ManagedObjects::Characteristic characteristic;
    characteristic.path = path;
    bool is_device = false;
    bool is_characteristic = false;

    while ((result = sd_bus_message_enter_container(reply.value, 'e', "sa{sv}")) > 0) {
      const char* raw_interface = nullptr;
      if ((result = sd_bus_message_read(reply.value, "s", &raw_interface)) < 0 ||
          (result = sd_bus_message_enter_container(reply.value, 'a', "{sv}")) < 0) {
        throw bus_error("parse BlueZ interface", result, error.value);
      }
      const std::string interface = raw_interface ? raw_interface : "";
      is_device = is_device || interface == kDevice;
      is_characteristic = is_characteristic || interface == kCharacteristic;

      while ((result = sd_bus_message_enter_container(reply.value, 'e', "sv")) > 0) {
        const char* raw_key = nullptr;
        if ((result = sd_bus_message_read(reply.value, "s", &raw_key)) < 0 ||
            (result = sd_bus_message_enter_container(reply.value, 'v', nullptr)) < 0) {
          throw bus_error("parse BlueZ property", result, error.value);
        }
        const std::string key = raw_key ? raw_key : "";
        char type = 0;
        const char* contents = nullptr;
        sd_bus_message_peek_type(reply.value, &type, &contents);

        if (interface == kDevice && (key == "Address" || key == "Name" || key == "Alias") &&
            type == 's') {
          const char* value = nullptr;
          sd_bus_message_read(reply.value, "s", &value);
          if (key == "Address") {
            device.address = value ? value : "";
          } else if (device.name.empty() || key == "Name") {
            device.name = value ? value : "";
          }
        } else if (interface == kDevice && key == "RSSI" && type == 'n') {
          int16_t value = 0;
          sd_bus_message_read(reply.value, "n", &value);
          device.rssi = value;
        } else if (interface == kDevice && key == "Paired" && type == 'b') {
          int value = 0;
          sd_bus_message_read(reply.value, "b", &value);
          device.paired = value != 0;
        } else if (interface == kDevice && key == "UUIDs" && type == 'a') {
          sd_bus_message_enter_container(reply.value, 'a', "s");
          const char* value = nullptr;
          while (sd_bus_message_read(reply.value, "s", &value) > 0) {
            device.service_match =
                device.service_match || lowercase(value ? value : "") == kServiceUuid;
          }
          sd_bus_message_exit_container(reply.value);
        } else if (interface == kDevice && key == "ManufacturerData" && type == 'a') {
          sd_bus_message_enter_container(reply.value, 'a', "{qv}");
          while (sd_bus_message_enter_container(reply.value, 'e', "qv") > 0) {
            uint16_t company = 0;
            sd_bus_message_read(reply.value, "q", &company);
            sd_bus_message_enter_container(reply.value, 'v', "ay");
            const void* bytes = nullptr;
            size_t size = 0;
            sd_bus_message_read_array(reply.value, 'y', &bytes, &size);
            const auto* data = static_cast<const uint8_t*>(bytes);
            device.manufacturer_match =
                device.manufacturer_match ||
                (company == 0x0093 && size == 2 && data[0] == 0xe0 && data[1] == 0x00);
            sd_bus_message_exit_container(reply.value);
            sd_bus_message_exit_container(reply.value);
          }
          sd_bus_message_exit_container(reply.value);
        } else if (interface == kCharacteristic && key == "UUID" && type == 's') {
          const char* value = nullptr;
          sd_bus_message_read(reply.value, "s", &value);
          characteristic.uuid = lowercase(value ? value : "");
        } else {
          skip_current(reply.value, type, contents);
        }
        sd_bus_message_exit_container(reply.value);
        sd_bus_message_exit_container(reply.value);
      }
      if (result < 0 || sd_bus_message_exit_container(reply.value) < 0 ||
          sd_bus_message_exit_container(reply.value) < 0) {
        throw std::runtime_error("malformed BlueZ interface dictionary");
      }
    }
    if (result < 0 || sd_bus_message_exit_container(reply.value) < 0 ||
        sd_bus_message_exit_container(reply.value) < 0) {
      throw std::runtime_error("malformed BlueZ object dictionary");
    }
    if (path.find("/org/bluez/hci") == 0 && path.find("/dev_") == std::string::npos) {
      objects.adapters.push_back(path);
    }
    if (is_device && !device.address.empty()) {
      objects.devices.push_back(std::move(device));
    }
    if (is_characteristic && !characteristic.uuid.empty()) {
      objects.characteristics.push_back(std::move(characteristic));
    }
  }
  if (result < 0 || sd_bus_message_exit_container(reply.value) < 0) {
    throw std::runtime_error("malformed BlueZ managed objects response");
  }
  return objects;
}

void BluezTransport::call_no_args(const std::string& path, const char* interface,
                                  const char* method, uint64_t timeout_usec) {
  Error error;
  Message request;
  Message reply;
  int result =
      sd_bus_message_new_method_call(bus_, &request.value, kBluez, path.c_str(), interface, method);
  if (result >= 0) {
    result = sd_bus_call(bus_, request.value, timeout_usec, &error.value, &reply.value);
  }
  if (result < 0) {
    throw bus_error(std::string(interface) + "." + method, result, error.value);
  }
}

std::vector<DiscoveredDevice> BluezTransport::scan(std::chrono::seconds timeout) {
  std::lock_guard<std::mutex> lock(mutex_);
  const ManagedObjects initial = managed_objects();
  if (initial.adapters.empty()) {
    throw std::runtime_error("no BlueZ adapter is available");
  }
  adapter_path_ = initial.adapters.front();

  Error error;
  Message filter;
  Message filter_reply;
  int result = sd_bus_message_new_method_call(bus_, &filter.value, kBluez, adapter_path_.c_str(),
                                              kAdapter, "SetDiscoveryFilter");
  if (result >= 0) {
    result = sd_bus_message_open_container(filter.value, 'a', "{sv}");
  }
  if (result >= 0) {
    result = sd_bus_message_open_container(filter.value, 'e', "sv");
  }
  if (result >= 0) {
    result = sd_bus_message_append(filter.value, "s", "UUIDs");
  }
  if (result >= 0) {
    result = sd_bus_message_open_container(filter.value, 'v', "as");
  }
  if (result >= 0) {
    result = sd_bus_message_open_container(filter.value, 'a', "s");
  }
  if (result >= 0) {
    result = sd_bus_message_append(filter.value, "s", kServiceUuid);
  }
  for (int index = 0; index < 4 && result >= 0; ++index) {
    result = sd_bus_message_close_container(filter.value);
  }
  if (result >= 0) {
    result = sd_bus_call(bus_, filter.value, 0, &error.value, &filter_reply.value);
  }
  if (result < 0) {
    throw bus_error("configure BlueZ discovery", result, error.value);
  }

  call_no_args(adapter_path_, kAdapter, "StartDiscovery");
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (std::chrono::steady_clock::now() < deadline) {
    while (sd_bus_process(bus_, nullptr) > 0) {
    }
    sd_bus_wait(bus_, 100000);
  }
  try {
    call_no_args(adapter_path_, kAdapter, "StopDiscovery");
  } catch (const std::exception&) {
  }
  std::vector<DiscoveredDevice> matches;
  for (auto& device : managed_objects().devices) {
    if (device.service_match && device.manufacturer_match) {
      matches.push_back(std::move(device));
    }
  }
  return matches;
}

void BluezTransport::resolve_selected_device() {
  const ManagedObjects objects = managed_objects();
  for (const auto& device : objects.devices) {
    if (address_equal(device.address, selected_address_) &&
        (device.service_match || device.paired)) {
      device_path_ = device.path;
      selected_name_ = device.name;
      const auto marker = device.path.find("/dev_");
      adapter_path_ = marker == std::string::npos ? "" : device.path.substr(0, marker);
      return;
    }
  }
  throw std::runtime_error("selected Madoka is not present in BlueZ");
}

void BluezTransport::select(const std::string& address) {
  std::lock_guard<std::mutex> lock(mutex_);
  selected_address_ = address;
  device_path_.clear();
  notify_path_.clear();
  write_path_.clear();
  resolve_selected_device();
}

int BluezTransport::agent_authorize(sd_bus_message* message, void* userdata, sd_bus_error* error) {
  auto* self = static_cast<BluezTransport*>(userdata);
  const char* device = nullptr;
  const char* member = sd_bus_message_get_member(message);
  if (member && std::strcmp(member, "AuthorizeService") == 0) {
    const char* uuid = nullptr;
    sd_bus_message_read(message, "os", &device, &uuid);
  } else if (member && std::strcmp(member, "RequestConfirmation") == 0) {
    uint32_t passkey = 0;
    sd_bus_message_read(message, "ou", &device, &passkey);
    if (device && self->pairing_path_ == device) {
      const int signal_result =
          sd_bus_emit_signal(self->agent_bus_, "/org/madoka/Bridge1", "org.madoka.Bridge1",
                             "PairingCode", "su", self->selected_address_.c_str(), passkey);
      if (signal_result < 0) {
        return sd_bus_error_set_const(error, "org.bluez.Error.Failed",
                                      "could not publish pairing code");
      }
    }
  } else {
    sd_bus_message_read(message, "o", &device);
  }
  if (!device || self->pairing_path_ != device) {
    return sd_bus_error_set_const(error, "org.bluez.Error.Rejected",
                                  "pairing agent is restricted to the selected Madoka");
  }
  return sd_bus_reply_method_return(message, "");
}

int BluezTransport::agent_cancel(sd_bus_message* message, void*, sd_bus_error*) {
  return sd_bus_reply_method_return(message, "");
}

void BluezTransport::pair(const std::string& address) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    selected_address_ = address;
    try {
      resolve_selected_device();
      if (bool_property(device_path_, kDevice, "Paired")) {
        return;
      }
    } catch (const std::exception&) {
    }
  }

  const auto devices = scan(std::chrono::seconds(5));
  const auto selected = std::find_if(devices.begin(), devices.end(), [&](const auto& device) {
    return address_equal(device.address, address);
  });
  if (selected == devices.end()) {
    throw std::runtime_error("selected Madoka was not found during pairing discovery");
  }

  std::lock_guard<std::mutex> lock(mutex_);
  selected_address_ = address;
  resolve_selected_device();
  pairing_path_ = device_path_;
  static const sd_bus_vtable agent_vtable[] = {
      SD_BUS_VTABLE_START(0),
      SD_BUS_METHOD("RequestConfirmation", "ou", "", agent_authorize, SD_BUS_VTABLE_UNPRIVILEGED),
      SD_BUS_METHOD("RequestAuthorization", "o", "", agent_authorize, SD_BUS_VTABLE_UNPRIVILEGED),
      SD_BUS_METHOD("AuthorizeService", "os", "", agent_authorize, SD_BUS_VTABLE_UNPRIVILEGED),
      SD_BUS_METHOD("Cancel", "", "", agent_cancel, SD_BUS_VTABLE_UNPRIVILEGED),
      SD_BUS_METHOD("Release", "", "", agent_cancel, SD_BUS_VTABLE_UNPRIVILEGED),
      SD_BUS_VTABLE_END};
  int result = sd_bus_open_system(&agent_bus_);
  if (result >= 0) {
    result =
        sd_bus_add_object_vtable(agent_bus_, &agent_slot_, kAgentPath, kAgent, agent_vtable, this);
  }
  if (result < 0) {
    stop_agent();
    throw std::runtime_error(std::string("open pairing agent bus: ") + std::strerror(-result));
  }
  Error error;
  Message reply;
  result = sd_bus_call_method(agent_bus_, kBluez, "/org/bluez", kAgentManager, "RegisterAgent",
                              &error.value, &reply.value, "os", kAgentPath, "DisplayYesNo");
  if (result < 0) {
    stop_agent();
    throw bus_error("register BlueZ pairing agent", result, error.value);
  }
  agent_running_ = true;
  agent_thread_ = std::thread([this] {
    while (agent_running_) {
      int processed = 0;
      while ((processed = sd_bus_process(agent_bus_, nullptr)) > 0) {
      }
      if (processed < 0) {
        agent_running_ = false;
        return;
      }
      sd_bus_wait(agent_bus_, 50000);
    }
  });
  try {
    call_no_args(device_path_, kDevice, "Pair", 60ULL * 1000 * 1000);
  } catch (...) {
    stop_agent();
    throw;
  }
  stop_agent();
}

void BluezTransport::stop_agent() noexcept {
  agent_running_ = false;
  if (agent_thread_.joinable()) {
    agent_thread_.join();
  }
  if (agent_bus_) {
    sd_bus_call_method(agent_bus_, kBluez, "/org/bluez", kAgentManager, "UnregisterAgent", nullptr,
                       nullptr, "o", kAgentPath);
  }
  sd_bus_slot_unref(agent_slot_);
  agent_slot_ = nullptr;
  sd_bus_unref(agent_bus_);
  agent_bus_ = nullptr;
  pairing_path_.clear();
}

bool BluezTransport::bool_property(const std::string& path, const char* interface,
                                   const char* property) {
  Error error;
  Message reply;
  int result = sd_bus_call_method(bus_, kBluez, path.c_str(), kProperties, "Get", &error.value,
                                  &reply.value, "ss", interface, property);
  int value = 0;
  if (result >= 0) {
    result = sd_bus_message_enter_container(reply.value, 'v', "b");
  }
  if (result >= 0) {
    result = sd_bus_message_read(reply.value, "b", &value);
  }
  if (result < 0) {
    throw bus_error(std::string("read ") + property, result, error.value);
  }
  return value != 0;
}

void BluezTransport::unpair(const std::string& address) {
  std::lock_guard<std::mutex> lock(mutex_);
  selected_address_ = address;
  resolve_selected_device();
  disconnect();
  Error error;
  Message reply;
  const int result =
      sd_bus_call_method(bus_, kBluez, adapter_path_.c_str(), kAdapter, "RemoveDevice",
                         &error.value, &reply.value, "o", device_path_.c_str());
  if (result < 0) {
    throw bus_error("remove BlueZ device", result, error.value);
  }
  selected_address_.clear();
  selected_name_.clear();
  device_path_.clear();
}

void BluezTransport::resolve_characteristics() {
  notify_path_.clear();
  write_path_.clear();
  for (const auto& characteristic : managed_objects().characteristics) {
    if (characteristic.path.find(device_path_ + "/") != 0) {
      continue;
    }
    if (characteristic.uuid == kNotifyUuid) {
      notify_path_ = characteristic.path;
    } else if (characteristic.uuid == kWriteUuid) {
      write_path_ = characteristic.path;
    }
  }
  if (notify_path_.empty() || write_path_.empty()) {
    throw std::runtime_error("Madoka management characteristics are unavailable");
  }
}

void BluezTransport::connect() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (selected_address_.empty()) {
    throw std::runtime_error("no Madoka has been selected");
  }
  resolve_selected_device();
  if (!bool_property(device_path_, kDevice, "Connected")) {
    call_no_args(device_path_, kDevice, "Connect", 30ULL * 1000 * 1000);
  }
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
  while (!bool_property(device_path_, kDevice, "ServicesResolved")) {
    if (std::chrono::steady_clock::now() >= deadline) {
      throw std::runtime_error("timed out waiting for Madoka GATT services");
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  resolve_characteristics();
  int result = sd_bus_match_signal(bus_, &notify_slot_, kBluez, notify_path_.c_str(), kProperties,
                                   "PropertiesChanged", notification, this);
  if (result < 0) {
    throw std::runtime_error(std::string("subscribe to notifications: ") + std::strerror(-result));
  }
  call_no_args(notify_path_, kCharacteristic, "StartNotify");
}

void BluezTransport::disconnect() noexcept {
  sd_bus_slot_unref(notify_slot_);
  notify_slot_ = nullptr;
  if (bus_ && !notify_path_.empty()) {
    sd_bus_call_method(bus_, kBluez, notify_path_.c_str(), kCharacteristic, "StopNotify", nullptr,
                       nullptr, "");
  }
  if (bus_ && !device_path_.empty()) {
    sd_bus_call_method(bus_, kBluez, device_path_.c_str(), kDevice, "Disconnect", nullptr, nullptr,
                       "");
  }
  notify_path_.clear();
  write_path_.clear();
  pending_response_.reset();
  pending_error_.reset();
  reassembler_.reset();
}

bool BluezTransport::connected() const {
  if (!bus_ || device_path_.empty() || notify_path_.empty() || write_path_.empty()) {
    return false;
  }
  try {
    return const_cast<BluezTransport*>(this)->bool_property(device_path_, kDevice, "Connected");
  } catch (const std::exception&) {
    return false;
  }
}

std::string BluezTransport::selected_name() const {
  return selected_name_;
}

int BluezTransport::notification(sd_bus_message* message, void* userdata, sd_bus_error*) {
  try {
    static_cast<BluezTransport*>(userdata)->process_notification(message);
  } catch (const std::exception& error) {
    static_cast<BluezTransport*>(userdata)->pending_error_ = error.what();
  }
  return 0;
}

void BluezTransport::process_notification(sd_bus_message* message) {
  const char* interface = nullptr;
  int result = sd_bus_message_read(message, "s", &interface);
  if (result < 0 || !interface || std::strcmp(interface, kCharacteristic) != 0) {
    return;
  }
  result = sd_bus_message_enter_container(message, 'a', "{sv}");
  while (result > 0 && (result = sd_bus_message_enter_container(message, 'e', "sv")) > 0) {
    const char* key = nullptr;
    sd_bus_message_read(message, "s", &key);
    sd_bus_message_enter_container(message, 'v', nullptr);
    if (key && std::strcmp(key, "Value") == 0) {
      const void* bytes = nullptr;
      size_t size = 0;
      sd_bus_message_read_array(message, 'y', &bytes, &size);
      const auto* begin = static_cast<const uint8_t*>(bytes);
      const auto rebuilt = reassembler_.push(std::vector<uint8_t>(begin, begin + size));
      if (rebuilt) {
        pending_response_ = parse_response(*rebuilt, pending_function_);
      }
    } else {
      char type = 0;
      const char* contents = nullptr;
      sd_bus_message_peek_type(message, &type, &contents);
      skip_current(message, type, contents);
    }
    sd_bus_message_exit_container(message);
    sd_bus_message_exit_container(message);
  }
}

void BluezTransport::write_chunk(const std::vector<uint8_t>& chunk) {
  Error error;
  Message request;
  Message reply;
  int result = sd_bus_message_new_method_call(bus_, &request.value, kBluez, write_path_.c_str(),
                                              kCharacteristic, "WriteValue");
  if (result >= 0) {
    result = sd_bus_message_append_array(request.value, 'y', chunk.data(), chunk.size());
  }
  if (result >= 0) {
    result = sd_bus_message_open_container(request.value, 'a', "{sv}");
  }
  if (result >= 0) {
    result = sd_bus_message_close_container(request.value);
  }
  if (result >= 0) {
    result = sd_bus_call(bus_, request.value, request_timeout_.count() * 1000, &error.value,
                         &reply.value);
  }
  if (result < 0) {
    throw bus_error("write Madoka GATT chunk", result, error.value);
  }
}

Response BluezTransport::transact(uint16_t function, const Arguments& arguments) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!connected()) {
    throw std::runtime_error("Madoka is disconnected");
  }
  pending_function_ = function;
  pending_response_.reset();
  pending_error_.reset();
  reassembler_.reset();
  for (const auto& chunk : fragment(request(function, arguments))) {
    write_chunk(chunk);
  }
  const auto deadline = std::chrono::steady_clock::now() + request_timeout_;
  while (!pending_response_ && !pending_error_) {
    int result = 0;
    while ((result = sd_bus_process(bus_, nullptr)) > 0) {
    }
    if (result < 0) {
      throw std::runtime_error(std::string("process BlueZ notification: ") +
                               std::strerror(-result));
    }
    if (std::chrono::steady_clock::now() >= deadline) {
      throw std::runtime_error("Madoka request timed out");
    }
    sd_bus_wait(bus_, 100000);
  }
  if (pending_error_) {
    throw ProtocolError(*pending_error_);
  }
  return *pending_response_;
}
}  // namespace madoka
