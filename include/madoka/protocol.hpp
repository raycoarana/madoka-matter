#pragma once
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <vector>

namespace madoka {
constexpr std::size_t kBleMtu = 20;
constexpr std::size_t kMaxPayload = 240;

struct ProtocolError : std::runtime_error {
  using runtime_error::runtime_error;
};

// Madoka packets are split into [sequence, total, payload...] BLE values.
std::vector<std::vector<uint8_t>> fragment(const std::vector<uint8_t>& message);

class Reassembler {
 public:
  explicit Reassembler(std::chrono::milliseconds timeout = std::chrono::seconds(5));
  std::optional<std::vector<uint8_t>> push(
      const std::vector<uint8_t>& chunk,
      std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
  void reset();

 private:
  std::chrono::milliseconds timeout_;
  std::optional<std::chrono::steady_clock::time_point> started_;
  uint8_t total_ = 0;
  std::map<uint8_t, std::vector<uint8_t>> chunks_;
};

// Bluetooth GATT Profile 16-bit SFLOAT (12-bit mantissa, 4-bit base-10 exponent).
double decode_gfloat(uint16_t raw);
uint16_t encode_gfloat(double value);

enum class Mode : uint8_t {
  Fan = 0,
  Dry = 1,
  Auto = 2,
  Cool = 3,
  Heat = 4,
  Ventilation = 5
};
const char* mode_name(Mode mode);
std::optional<Mode> parse_mode(const char* value);
bool supports_setpoint(Mode mode);

using Arguments = std::map<uint8_t, std::vector<uint8_t>>;
std::vector<uint8_t> request(uint16_t function, const Arguments& args = {});
struct Response {
  uint16_t function;
  Arguments values;
};
Response parse_response(const std::vector<uint8_t>& payload, uint16_t expected_function);
constexpr uint16_t kGetPower = 0x0020, kSetPower = 0x4020;
constexpr uint16_t kGetMode = 0x0030, kSetMode = 0x4030;
constexpr uint16_t kGetSetpoint = 0x0040, kSetSetpoint = 0x4040;
constexpr uint16_t kGetSensors = 0x0110;
}  // namespace madoka
