#include "madoka/state.hpp"

#include <iomanip>
#include <sstream>

namespace madoka {
static std::string esc(const std::string& s) {
  std::string o;
  for (char c : s) {
    if (c == '\n') {
      o += "\\n";
      continue;
    }
    if (c == '"' || c == '\\') {
      o += '\\';
    }
    o += c;
  }
  return o;
}
template <class T>
static void opt(std::ostringstream& o, const std::optional<T>& v) {
  if (v) {
    o << *v;
  } else {
    o << "null";
  }
}
static void str(std::ostringstream& o, const std::optional<std::string>& v) {
  if (v) {
    o << '"' << esc(*v) << '"';
  } else {
    o << "null";
  }
}
std::string status_json(const Status& s, bool ok) {
  std::ostringstream o;
  o << std::boolalpha << std::setprecision(10) << "{\"ok\":" << ok << ",\"paired\":" << s.paired;
  o << ",\"address\":";
  str(o, s.address);
  o << ",\"name\":";
  str(o, s.name);
  o << ",\"connection\":\"" << esc(s.connection) << "\",\"power\":";
  opt(o, s.power);
  o << ",\"operation_mode\":";
  if (s.mode) {
    o << '"' << mode_name(*s.mode) << '"';
  } else {
    o << "null";
  }
  o << ",\"target_temperature_c\":";
  opt(o, s.target);
  o << ",\"indoor_temperature_c\":";
  opt(o, s.indoor);
  o << ",\"outdoor_temperature_c\":";
  opt(o, s.outdoor);
  o << ",\"last_updated\":";
  opt(o, s.last_updated);
  o << ",\"last_error\":";
  str(o, s.last_error);
  return o.str() + "}";
}
}  // namespace madoka
