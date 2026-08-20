#include "madoka/protocol.hpp"

#include <cassert>
#include <cmath>
#include <iostream>

#include "madoka/controller.hpp"
#include "madoka/state.hpp"

namespace {
std::vector<uint8_t> temperature(double value) {
  const uint16_t raw = madoka::encode_gfloat(value);
  return {static_cast<uint8_t>(raw >> 8), static_cast<uint8_t>(raw)};
}

class FakeTransport : public madoka::ProtocolTransport {
 public:
  madoka::Response transact(uint16_t function, const madoka::Arguments& arguments) override {
    calls.push_back({function, arguments});
    switch (function) {
      case madoka::kGetPower:
        return {function, {{0x20, {static_cast<uint8_t>(power)}}}};
      case madoka::kSetPower:
        power = arguments.at(0x20).at(0) != 0;
        return {function, arguments};
      case madoka::kGetMode:
        return {function, {{0x20, {static_cast<uint8_t>(mode)}}}};
      case madoka::kSetMode:
        mode = static_cast<madoka::Mode>(arguments.at(0x20).at(0));
        return {function, arguments};
      case madoka::kGetSetpoint:
        return {function,
                {{0x20, temperature(cooling)},
                 {0x21, temperature(heating)},
                 {0xa2, temperature(16)},
                 {0xa3, temperature(10)},
                 {0xb2, temperature(30)},
                 {0xb3, temperature(28)}}};
      case madoka::kSetSetpoint:
        if (const auto found = arguments.find(0x20); found != arguments.end()) {
          cooling = madoka::decode_gfloat(
              static_cast<uint16_t>(found->second[0] << 8 | found->second[1]));
        }
        if (const auto found = arguments.find(0x21); found != arguments.end()) {
          heating = madoka::decode_gfloat(
              static_cast<uint16_t>(found->second[0] << 8 | found->second[1]));
        }
        return {function, arguments};
      case madoka::kGetSensors:
        return {function, {{0x40, {21}}, {0x41, {0xff}}}};
      default:
        throw madoka::ProtocolError("unexpected fake transaction");
    }
  }

  struct Call {
    uint16_t function;
    madoka::Arguments arguments;
  };
  bool power = false;
  madoka::Mode mode = madoka::Mode::Cool;
  double cooling = 22;
  double heating = 19;
  std::vector<Call> calls;
};
}  // namespace

int main() {
  std::vector<uint8_t> data(55);
  data[0] = 55;
  for (size_t i = 1; i < data.size(); ++i) {
    data[i] = i;
  }
  auto chunks = madoka::fragment(data);
  assert(chunks.size() == 3);
  madoka::Reassembler r;
  assert(!r.push(chunks[2]));
  assert(!r.push(chunks[0]));
  assert(r.push(chunks[1]).value() == data);
  std::vector<uint8_t> boundary_data(39, 0x5a);
  boundary_data[0] = boundary_data.size();
  chunks = madoka::fragment(boundary_data);
  assert(chunks.size() == 3);
  assert(!r.push(chunks[2]));
  assert(!r.push(chunks[1]));
  assert(r.push(chunks[0]).value() == boundary_data);
  for (double x : {-20.0, 0.0, 19.5, 42.2}) {
    assert(std::fabs(madoka::decode_gfloat(madoka::encode_gfloat(x)) - x) < .001);
  }
  assert(madoka::encode_gfloat(20.0) == 0x0a00);
  assert(std::fabs(madoka::decode_gfloat(0x09c0) - 19.5) < .001);
  bool threw = false;
  try {
    r.push({0, 1});
  } catch (const madoka::ProtocolError&) {
    threw = true;
  }
  assert(threw);
  assert(madoka::supports_setpoint(madoka::Mode::Auto));
  assert(!madoka::supports_setpoint(madoka::Mode::Fan));
  auto q = madoka::request(madoka::kGetPower);
  assert((q == std::vector<uint8_t>{6, 0, 0, 0x20, 0, 0}));
  auto set = madoka::request(madoka::kSetPower, {{0x20, {1}}});
  assert((set == std::vector<uint8_t>{7, 0, 0x40, 0x20, 0x20, 1, 1}));
  auto response = madoka::parse_response({7, 0, 0, 0x20, 0x20, 1, 1}, madoka::kGetPower);
  assert(response.values.at(0x20)[0] == 1);
  madoka::Status s;
  auto j = madoka::status_json(s);
  assert(j.find("\"target_temperature_c\":null") != std::string::npos);

  FakeTransport fake;
  madoka::Controller controller(fake);
  s.paired = true;
  s = controller.refresh(s);
  assert(!*s.power);
  assert(*s.mode == madoka::Mode::Cool);
  assert(*s.target == 22);
  assert(*s.indoor == 21);
  assert(!s.outdoor);
  s = controller.set_power(s, true);
  assert(*s.power);
  s = controller.set_target_temperature(s, 23.5);
  assert(*s.target == 23.5);
  assert(fake.cooling == 23.5);
  assert(fake.heating == 19);
  s = controller.set_mode(s, madoka::Mode::Auto);
  s = controller.set_target_temperature(s, 24);
  assert(fake.cooling == 24);
  assert(fake.heating == 24);
  s = controller.set_mode(s, madoka::Mode::Fan);
  threw = false;
  try {
    controller.set_target_temperature(s, 20);
  } catch (const madoka::DeviceRejected&) {
    threw = true;
  }
  assert(threw);
  s = controller.set_mode(s, madoka::Mode::Heat);
  threw = false;
  try {
    controller.set_target_temperature(s, 29);
  } catch (const madoka::DeviceRejected&) {
    threw = true;
  }
  assert(threw);
  std::cout << "protocol tests passed\n";
}
