#include "madoka/matter_bridge.hpp"

#include <cassert>
#include <cmath>
#include <iostream>

int main() {
  using madoka::matter::normalize_madoka_setpoint;
  using madoka::matter::SystemMode;
  using madoka::matter::to_centi_celsius;
  using madoka::matter::to_madoka_mode;
  using madoka::matter::to_matter_mode;

  assert(to_centi_celsius(21.125) == 2113);
  assert(to_centi_celsius(-5.25) == -525);
  assert(!to_centi_celsius(NAN));
  assert(!to_centi_celsius(400.0));
  assert(normalize_madoka_setpoint(2400) == 2400);
  assert(normalize_madoka_setpoint(2449) == 2400);
  assert(normalize_madoka_setpoint(2450) == 2500);
  assert(normalize_madoka_setpoint(2499) == 2500);
  assert(normalize_madoka_setpoint(-2450) == -2500);
  assert(to_matter_mode("auto") == SystemMode::Auto);
  assert(to_matter_mode("cool") == SystemMode::Cool);
  assert(to_matter_mode("heat") == SystemMode::Heat);
  assert(to_matter_mode("fan") == SystemMode::FanOnly);
  assert(to_matter_mode("ventilation") == SystemMode::FanOnly);
  assert(to_matter_mode("dry") == SystemMode::Dry);
  assert(!to_matter_mode("invalid"));
  assert(to_madoka_mode(SystemMode::Auto) == "auto");
  assert(to_madoka_mode(SystemMode::Cool) == "cool");
  assert(to_madoka_mode(SystemMode::Heat) == "heat");
  assert(to_madoka_mode(SystemMode::FanOnly) == "fan");
  assert(to_madoka_mode(SystemMode::Dry) == "dry");
  assert(!to_madoka_mode(SystemMode::Off));
  std::cout << "matter bridge mapping tests passed\n";
}
