#pragma once

#include <mutex>

#include "madoka/state.hpp"

namespace madoka {
class ProtocolTransport {
 public:
  virtual ~ProtocolTransport() = default;
  virtual Response transact(uint16_t function, const Arguments& arguments = {}) = 0;
};

struct DeviceRejected : ProtocolError {
  using ProtocolError::ProtocolError;
};

class Controller {
 public:
  explicit Controller(ProtocolTransport& transport);

  Status refresh(Status status);
  Status set_power(Status status, bool enabled);
  Status set_mode(Status status, Mode mode);
  Status set_target_temperature(Status status, double celsius);

 private:
  struct Setpoints {
    double cooling;
    double heating;
    std::optional<double> cooling_min;
    std::optional<double> cooling_max;
    std::optional<double> heating_min;
    std::optional<double> heating_max;
  };

  Response call(uint16_t function, const Arguments& arguments = {});
  bool read_power();
  Mode read_mode();
  Setpoints read_setpoints();
  void read_sensors(Status& status);

  ProtocolTransport& transport_;
  std::mutex transaction_mutex_;
};
}  // namespace madoka
