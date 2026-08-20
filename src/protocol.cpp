#include "madoka/protocol.hpp"

#include <cmath>
#include <cstring>
#include <limits>

namespace madoka {
std::vector<std::vector<uint8_t>> fragment(const std::vector<uint8_t>& message) {
  if (message.empty() || message.size() > kMaxPayload) {
    throw ProtocolError("invalid message size");
  }
  constexpr size_t payload = kBleMtu - 1;
  const size_t count = (message.size() + payload - 1) / payload;
  std::vector<std::vector<uint8_t>> out;
  for (size_t i = 0; i < count; ++i) {
    const auto begin = message.begin() + static_cast<std::ptrdiff_t>(i * payload);
    const auto end =
        message.begin() + static_cast<std::ptrdiff_t>(std::min(message.size(), (i + 1) * payload));
    std::vector<uint8_t> chunk{static_cast<uint8_t>(i)};
    chunk.insert(chunk.end(), begin, end);
    out.push_back(std::move(chunk));
  }
  return out;
}

Reassembler::Reassembler(std::chrono::milliseconds timeout) : timeout_(timeout) {}
void Reassembler::reset() {
  started_.reset();
  total_ = 0;
  chunks_.clear();
}
std::optional<std::vector<uint8_t>> Reassembler::push(const std::vector<uint8_t>& c,
                                                      std::chrono::steady_clock::time_point now) {
  if (c.size() < 2 || c.size() > kBleMtu) {
    throw ProtocolError("malformed chunk");
  }
  if (started_ && now - *started_ > timeout_) {
    reset();
    throw ProtocolError("reassembly timeout");
  }
  if (!started_) {
    started_ = now;
  }
  std::vector<uint8_t> body(c.begin() + 1, c.end());
  if (c[0] == 0) {
    if (body.empty() || body[0] < 4 || body[0] > kMaxPayload) {
      reset();
      throw ProtocolError("invalid declared length");
    }
    total_ = static_cast<uint8_t>((body[0] + kBleMtu - 1) / kBleMtu);
  }
  auto [it, inserted] = chunks_.emplace(c[0], body);
  if (!inserted && it->second != body) {
    reset();
    throw ProtocolError("conflicting duplicate chunk");
  }
  if (total_ == 0 || chunks_.size() != total_) {
    return std::nullopt;
  }
  std::vector<uint8_t> result;
  for (uint8_t i = 0; i < total_; ++i) {
    auto found = chunks_.find(i);
    if (found == chunks_.end()) {
      return std::nullopt;
    }
    result.insert(result.end(), found->second.begin(), found->second.end());
  }
  reset();
  if (result.size() > kMaxPayload || result.empty() || result[0] != result.size()) {
    throw ProtocolError("reassembled size mismatch");
  }
  return result;
}

double decode_gfloat(uint16_t raw) {
  int mantissa = raw & 0x0fff;
  if (mantissa & 0x0800) {
    mantissa -= 0x1000;
  }
  int exponent = (raw >> 12) & 0xf;
  if (exponent & 0x8) {
    exponent -= 0x10;
  }
  return mantissa * std::pow(10.0, exponent);
}
uint16_t encode_gfloat(double value) {
  if (!std::isfinite(value)) {
    throw ProtocolError("temperature is not finite");
  }
  for (int exponent = -8; exponent <= 7; ++exponent) {
    const double scaled = value / std::pow(10.0, exponent);
    const long mantissa = std::lround(scaled);
    if (mantissa >= -2048 && mantissa <= 2047 && std::fabs(scaled - mantissa) < 1e-6) {
      return static_cast<uint16_t>(((exponent & 0xf) << 12) | (mantissa & 0xfff));
    }
  }
  throw ProtocolError("temperature cannot be represented as GFLOAT");
}
const char* mode_name(Mode m) {
  static const char* names[] = {"fan", "dry", "auto", "cool", "heat", "ventilation"};
  return names[static_cast<unsigned>(m)];
}
std::optional<Mode> parse_mode(const char* s) {
  for (unsigned i = 0; i < 6; ++i) {
    if (std::strcmp(s, mode_name(static_cast<Mode>(i))) == 0) {
      return static_cast<Mode>(i);
    }
  }
  return {};
}
bool supports_setpoint(Mode m) {
  return m == Mode::Auto || m == Mode::Cool || m == Mode::Heat;
}
std::vector<uint8_t> request(uint16_t function, const Arguments& args) {
  std::vector<uint8_t> out{0, 0, static_cast<uint8_t>(function >> 8),
                           static_cast<uint8_t>(function)};
  if (args.empty()) {
    out.push_back(0);
    out.push_back(0);
  } else {
    for (const auto& [id, value] : args) {
      if (value.size() > 255) {
        throw ProtocolError("argument too large");
      }
      out.push_back(id);
      out.push_back(static_cast<uint8_t>(value.size()));
      out.insert(out.end(), value.begin(), value.end());
    }
  }
  if (out.size() > kMaxPayload) {
    throw ProtocolError("request too large");
  }
  out[0] = static_cast<uint8_t>(out.size());
  return out;
}
Response parse_response(const std::vector<uint8_t>& p, uint16_t expected) {
  if (p.size() < 4 || p.size() > kMaxPayload || p[0] != p.size() || p[1] != 0) {
    throw ProtocolError("malformed response header");
  }
  uint16_t fn = static_cast<uint16_t>(p[2] << 8 | p[3]);
  if (fn != expected) {
    throw ProtocolError("unexpected response function");
  }
  Response r{fn, {}};
  for (size_t i = 4; i < p.size();) {
    if (i + 2 > p.size()) {
      throw ProtocolError("truncated argument");
    }
    uint8_t id = p[i++], n = p[i++];
    if (n == 0xff) {
      r.values[id] = {};
      continue;
    }
    if (i + n > p.size()) {
      throw ProtocolError("truncated argument value");
    }
    if (!r.values.emplace(id, std::vector<uint8_t>(p.begin() + i, p.begin() + i + n)).second) {
      throw ProtocolError("duplicate argument");
    }
    i += n;
  }
  return r;
}
}  // namespace madoka
