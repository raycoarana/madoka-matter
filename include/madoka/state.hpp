#pragma once
#include <optional>
#include <string>

#include "madoka/protocol.hpp"

namespace madoka {
struct Status {
  bool paired = false;
  std::optional<std::string> address, name;
  std::string connection = "idle";
  std::optional<bool> power;
  std::optional<Mode> mode;
  std::optional<double> target, indoor, outdoor;
  std::optional<uint64_t> last_updated;
  std::optional<std::string> last_error;
};
std::string status_json(const Status& status, bool ok = true);
}  // namespace madoka
