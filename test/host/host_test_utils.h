/*
  host_test_utils.h
  Shared helpers for C++ host tests: STK500v2 frame construction, feeding
  bytes through stk500v2Process() and decoding/validating responses.
*/

#pragma once

#include <stdint.h>
#include <vector>

#include "V2commands.h"
#include "programmer/session.h"
#include "protocol/parser.h"
#include "host_hal.h"

namespace testutil {

inline std::vector<uint8_t> buildFrame(uint8_t seq,
                                       const std::vector<uint8_t>& body) {
  std::vector<uint8_t> f;
  f.push_back(MESSAGE_START);
  f.push_back(seq);
  f.push_back((uint8_t)(body.size() >> 8));
  f.push_back((uint8_t)(body.size() & 0xFF));
  f.push_back(TOKEN);
  uint8_t cs = MESSAGE_START ^ seq ^ f[2] ^ f[3] ^ TOKEN;
  for (uint8_t b : body) {
    f.push_back(b);
    cs ^= b;
  }
  f.push_back(cs);
  return f;
}

inline void feed(Session& s, const std::vector<uint8_t>& bytes) {
  for (uint8_t b : bytes) stk500v2Process(s, b);
}

// Sends one framed command and returns everything written to the fake serial
// port while processing it.
inline std::vector<uint8_t> send(Session& s, uint8_t seq,
                                 const std::vector<uint8_t>& body) {
  hosthal::clearSerialOut();
  feed(s, buildFrame(seq, body));
  return hosthal::takeSerialOut();
}

inline uint8_t xorAll(const uint8_t* data, size_t len) {
  uint8_t cs = 0;
  for (size_t i = 0; i < len; i++) cs ^= data[i];
  return cs;
}

// True if raw is exactly one well-formed STK500v2 frame.
inline bool frameIsValid(const std::vector<uint8_t>& raw) {
  if (raw.size() < 6) return false;
  if (raw[0] != MESSAGE_START || raw[4] != TOKEN) return false;
  uint16_t len = (uint16_t)((raw[2] << 8) | raw[3]);
  if ((size_t)len + 6 != raw.size()) return false;
  return xorAll(raw.data(), raw.size() - 1) == raw.back();
}

inline uint8_t frameSeq(const std::vector<uint8_t>& raw) {
  return raw.size() >= 2 ? raw[1] : 0;
}

// Body bytes (without header and checksum) of a valid response frame.
inline std::vector<uint8_t> frameBody(const std::vector<uint8_t>& raw) {
  if (!frameIsValid(raw)) return std::vector<uint8_t>();
  return std::vector<uint8_t>(raw.begin() + 5, raw.end() - 1);
}

}  // namespace testutil
