#include "madoka/protocol.hpp"

#include <cassert>
#include <cmath>
#include <iostream>

#include "madoka/state.hpp"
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
  for (double x : {-20.0, 0.0, 19.5, 42.2}) {
    assert(std::fabs(madoka::decode_gfloat(madoka::encode_gfloat(x)) - x) < .001);
  }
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
  std::cout << "protocol tests passed\n";
}
