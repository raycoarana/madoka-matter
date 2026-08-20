#pragma once

#include <systemd/sd-bus.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "madoka/controller.hpp"

namespace madoka {
struct DiscoveredDevice {
  std::string path;
  std::string address;
  std::string name;
  std::optional<int16_t> rssi;
  bool paired = false;
  bool service_match = false;
  bool manufacturer_match = false;
};

class BluezTransport : public ProtocolTransport {
 public:
  explicit BluezTransport(std::chrono::milliseconds request_timeout = std::chrono::seconds(5));
  ~BluezTransport() override;
  BluezTransport(const BluezTransport&) = delete;
  BluezTransport& operator=(const BluezTransport&) = delete;

  std::vector<DiscoveredDevice> scan(std::chrono::seconds timeout);
  void pair(const std::string& address);
  void unpair(const std::string& address);
  void select(const std::string& address);
  void connect();
  void disconnect() noexcept;
  bool connected() const;
  std::string selected_name() const;
  Response transact(uint16_t function, const Arguments& arguments = {}) override;

 private:
  struct ManagedObjects;
  static int notification(sd_bus_message* message, void* userdata, sd_bus_error* error);
  static int agent_authorize(sd_bus_message* message, void* userdata, sd_bus_error* error);
  static int agent_cancel(sd_bus_message* message, void* userdata, sd_bus_error* error);

  void open_bus();
  ManagedObjects managed_objects();
  void resolve_selected_device();
  void resolve_characteristics();
  void process_notification(sd_bus_message* message);
  void write_chunk(const std::vector<uint8_t>& chunk);
  void stop_agent() noexcept;
  void call_no_args(const std::string& path, const char* interface, const char* method,
                    uint64_t timeout_usec = 0);
  bool bool_property(const std::string& path, const char* interface, const char* property);

  sd_bus* bus_ = nullptr;
  sd_bus* agent_bus_ = nullptr;
  sd_bus_slot* notify_slot_ = nullptr;
  sd_bus_slot* agent_slot_ = nullptr;
  std::chrono::milliseconds request_timeout_;
  std::string selected_address_;
  std::string selected_name_;
  std::string device_path_;
  std::string adapter_path_;
  std::string notify_path_;
  std::string write_path_;
  std::string pairing_path_;
  std::atomic_bool agent_running_{false};
  std::thread agent_thread_;
  Reassembler reassembler_;
  std::optional<Response> pending_response_;
  std::optional<std::string> pending_error_;
  uint16_t pending_function_ = 0;
  mutable std::mutex mutex_;
};
}  // namespace madoka
