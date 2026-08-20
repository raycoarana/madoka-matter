#pragma once

#include <systemd/sd-bus.h>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace madoka::matter {

enum class SystemMode : uint8_t {
  Off = 0,
  Auto = 1,
  Cool = 3,
  Heat = 4,
  FanOnly = 7,
  Dry = 8
};

struct ThermostatState {
  bool paired = false;
  bool connected = false;
  std::optional<bool> power;
  std::optional<SystemMode> mode;
  std::optional<int16_t> target_centi_celsius;
  std::optional<int16_t> indoor_centi_celsius;
  std::optional<int16_t> outdoor_centi_celsius;
  std::optional<std::string> error;
};

std::optional<int16_t> to_centi_celsius(double celsius);
int16_t normalize_madoka_setpoint(int16_t centi_celsius);
std::optional<SystemMode> to_matter_mode(const std::string& mode);
std::optional<std::string> to_madoka_mode(SystemMode mode);

class MatterBridge {
 public:
  using StatusCallback = std::function<void(const ThermostatState&)>;

  explicit MatterBridge(StatusCallback callback);
  ~MatterBridge();
  MatterBridge(const MatterBridge&) = delete;
  MatterBridge& operator=(const MatterBridge&) = delete;

  bool start();
  void stop();
  void set_power(bool enabled);
  void set_target_temperature(int16_t centi_celsius);
  void set_mode(SystemMode mode);

 private:
  enum class CommandType {
    Refresh,
    Power,
    Temperature,
    Mode
  };
  struct Command {
    CommandType type;
    bool enabled = false;
    int16_t temperature = 0;
    SystemMode mode = SystemMode::Off;
  };

  static int status_changed(sd_bus_message* message, void* userdata, sd_bus_error* error);
  void enqueue(Command command);
  void run();
  void execute(const Command& command);
  void consume_status(sd_bus_message* message);
  void report_error(const std::string& message);

  StatusCallback callback_;
  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<Command> commands_;
  bool stopping_ = false;
  std::thread worker_;
  sd_bus* bus_ = nullptr;
  sd_bus_slot* signal_slot_ = nullptr;
};

}  // namespace madoka::matter
