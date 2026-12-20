/*
  commands_test_utils.h
  Shared helpers for command/hardware host tests: fresh Session + fake HAL,
  simple response assertion, event-log queries.
*/

#pragma once

#include <stdint.h>
#include <vector>

#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "test_runner.h"

namespace cmdtest {

inline Session fresh() {
  Session s;
  sessionInitDefaults(s);
  hosthal::reset();
  return s;
}

inline void expectSimpleResponse(const std::vector<uint8_t>& resp, uint8_t seq,
                                 uint8_t cmd, uint8_t status) {
  CHECK(testutil::frameIsValid(resp));
  CHECK_EQ((int)testutil::frameSeq(resp), (int)seq);
  CHECK_BYTES_EQ(testutil::frameBody(resp), (std::vector<uint8_t>{cmd, status}));
}

// True if any pin/port/SPI/clock/delay activity was recorded (serial writes
// and UI trace calls are not hardware activity).
inline bool hasHardwareActivity() {
  for (const hosthal::Event& e : hosthal::events()) {
    switch (e.type) {
      case hosthal::EventType::SerialWrite:
      case hosthal::EventType::UiCall:
      case hosthal::EventType::SerialBegin:
        break;
      default:
        return true;
    }
  }
  return false;
}

// Counts level changes of (port & mask) over PortWrite events in [from, to),
// starting from the given initial bit level.
inline int countBitTransitions(uint8_t port, uint8_t mask, size_t from = 0,
                               size_t to = (size_t)-1, bool initial = false) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  if (to > ev.size()) to = ev.size();
  bool prev = initial;
  int transitions = 0;
  for (size_t i = from; i < to; i++) {
    if (ev[i].type != hosthal::EventType::PortWrite || ev[i].a != port) continue;
    bool cur = (ev[i].b & mask) != 0;
    if (cur != prev) transitions++;
    prev = cur;
  }
  return transitions;
}

// Index of the first PortWrite event to port with (value & mask) == expected,
// starting at 'from'; returns -1 if absent.
inline int findPortWrite(uint8_t port, uint8_t mask, uint8_t expected,
                         size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::PortWrite && ev[i].a == port &&
        (ev[i].b & mask) == expected) {
      return (int)i;
    }
  }
  return -1;
}

inline bool hasEvent(hosthal::EventType type, uint32_t a, size_t from = 0,
                     size_t to = (size_t)-1) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  if (to > ev.size()) to = ev.size();
  for (size_t i = from; i < to; i++) {
    if (ev[i].type == type && ev[i].a == a) return true;
  }
  return false;
}

}  // namespace cmdtest
