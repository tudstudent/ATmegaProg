/*
  hvpp_test_utils.h
  Shared helpers for the HVPP correctness test suites: fixture-profile logical
  pin mapping (both frontends), pin/event tracing, XTAL bus-cycle decoding,
  prepared HVPP sessions and no-activity failure assertions.
*/

#pragma once

#include <vector>

#include "V2commands.h"
#include "config.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "test_runner.h"
#include "commands_test_utils.h"

namespace hvpptest {


// Fixture profile (package 10) logical pins used by HVPP bus operations.
const uint8_t kLpData0 = 1;
const uint8_t kLpPagel = 9;
const uint8_t kLpXa1 = 10;
const uint8_t kLpXa0 = 11;
const uint8_t kLpBs1 = 12;
const uint8_t kLpBs2 = 13;
const uint8_t kLpOe = 14;
const uint8_t kLpWr = 15;
const uint8_t kLpRdy = 16;
const uint8_t kLpXtal = 17;

struct PinRef {
  uint8_t port;
  uint8_t mask;
};

inline PinRef logicalPin(uint8_t lp) {
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  static const uint8_t ports[6] = {HAL_PORTF, HAL_PORTK, HAL_PORTL,
                                   HAL_PORTC, HAL_PORTA, HAL_PORTB};
  return {ports[lp >> 3], (uint8_t)(1 << (lp & 7))};
#else
  if (lp >= 1 && lp <= 8) return {HAL_PORTA, (uint8_t)(1 << (lp - 1))};
  switch (lp) {
    case 9: return {HAL_PORTC, (uint8_t)(1 << 1)};   // PAGEL PC1
    case 10: return {HAL_PORTC, (uint8_t)(1 << 2)};  // XA1 PC2
    case 11: return {HAL_PORTC, (uint8_t)(1 << 3)};  // XA0 PC3
    case 12: return {HAL_PORTC, (uint8_t)(1 << 4)};  // BS1 PC4
    case 13: return {HAL_PORTC, (uint8_t)(1 << 0)};  // BS2 PC0
    case 14: return {HAL_PORTC, (uint8_t)(1 << 6)};  // OE PC6
    case 15: return {HAL_PORTC, (uint8_t)(1 << 5)};  // WR PC5
    case 16: return {HAL_PORTC, (uint8_t)(1 << 7)};  // RDY PC7
    case 17: return {HAL_PORTD, (uint8_t)(1 << 7)};  // XTAL PD7
    default: return {0, 0};
  }
#endif
}

inline void driveRdy(bool high) {
  PinRef p = logicalPin(kLpRdy);
  hosthal::driveExternal(p.port, p.mask, high ? p.mask : 0);
}

inline void driveDataBus(uint8_t value) {
  for (int i = 0; i < 8; i++) {
    PinRef p = logicalPin((uint8_t)(kLpData0 + i));
    hosthal::driveExternal(p.port, p.mask, (value & (1 << i)) ? p.mask : 0);
  }
}

// Logical pin level after applying events[0..eventIndex-1] (events are PortWrite
// snapshots of the whole port, so scanning is sufficient).
inline bool levelAt(int eventIndex, uint8_t lp) {
  PinRef pin = logicalPin(lp);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  int limit = eventIndex < (int)ev.size() ? eventIndex : (int)ev.size();
  bool level = false;
  for (int i = 0; i < limit; i++) {
    if (ev[i].type == hosthal::EventType::PortWrite && ev[i].a == pin.port) {
      level = (ev[i].b & pin.mask) != 0;
    }
  }
  return level;
}

inline uint8_t dataBusAt(int eventIndex) {
  uint8_t v = 0;
  for (int i = 0; i < 8; i++) {
    if (levelAt(eventIndex, (uint8_t)(kLpData0 + i))) v |= (uint8_t)(1 << i);
  }
  return v;
}

// First PortWrite event in [from, to) that leaves the logical pin at 'level'.
inline int findPinWrite(uint8_t lp, bool level, size_t from = 0, size_t to = (size_t)-1) {
  PinRef pin = logicalPin(lp);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  if (to > ev.size()) to = ev.size();
  for (size_t i = from; i < to; i++) {
    if (ev[i].type == hosthal::EventType::PortWrite && ev[i].a == pin.port &&
        (((ev[i].b & pin.mask) != 0) == level)) {
      return (int)i;
    }
  }
  return -1;
}

inline int findLastPinWrite(uint8_t lp, bool level) {
  PinRef pin = logicalPin(lp);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (int i = (int)ev.size() - 1; i >= 0; i--) {
    if (ev[i].type == hosthal::EventType::PortWrite && ev[i].a == pin.port &&
        (((ev[i].b & pin.mask) != 0) == level)) {
      return i;
    }
  }
  return -1;
}

// First PortWrite in [from, to) where the logical pin changes to 'level'.
// Unlike findPinWrite this only matches real edges, not every port write that
// carries the level while another pin on the same port is rewritten.
inline int findPinEdge(uint8_t lp, bool level, size_t from = 0,
                       size_t to = (size_t)-1, bool initial = false) {
  PinRef pin = logicalPin(lp);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  if (to > ev.size()) to = ev.size();
  bool prev = initial;
  for (size_t i = 0; i < from && i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::PortWrite && ev[i].a == pin.port) {
      prev = (ev[i].b & pin.mask) != 0;
    }
  }
  for (size_t i = from; i < to; i++) {
    if (ev[i].type == hosthal::EventType::PortWrite && ev[i].a == pin.port) {
      bool cur = (ev[i].b & pin.mask) != 0;
      if (cur != prev && cur == level) return (int)i;
      prev = cur;
    }
  }
  return -1;
}

inline int findLastPinEdge(uint8_t lp, bool level, bool initial = false) {
  PinRef pin = logicalPin(lp);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  bool prev = initial;
  int last = -1;
  for (size_t i = 0; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::PortWrite && ev[i].a == pin.port) {
      bool cur = (ev[i].b & pin.mask) != 0;
      if (cur != prev && cur == level) last = (int)i;
      prev = cur;
    }
  }
  return last;
}

inline int countPinEdges(uint8_t lp, bool level, bool initial = false) {
  PinRef pin = logicalPin(lp);
  bool prev = initial;
  int count = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::PortWrite && e.a == pin.port) {
      bool cur = (e.b & pin.mask) != 0;
      if (cur != prev && cur == level) count++;
      prev = cur;
    }
  }
  return count;
}

inline int countPinWrites(uint8_t lp, bool level) {
  PinRef pin = logicalPin(lp);
  int count = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::PortWrite && e.a == pin.port &&
        (((e.b & pin.mask) != 0) == level)) {
      count++;
    }
  }
  return count;
}

struct XtalOp {
  bool xa1;
  bool xa0;
  bool bs1;
  bool bs2;
  uint8_t data;
};

inline XtalOp decodeXtalOp(int eventIndex) {
  XtalOp op;
  op.xa1 = levelAt(eventIndex, kLpXa1);
  op.xa0 = levelAt(eventIndex, kLpXa0);
  op.bs1 = levelAt(eventIndex, kLpBs1);
  op.bs2 = levelAt(eventIndex, kLpBs2);
  op.data = dataBusAt(eventIndex);
  return op;
}

// XTAL1 rising-edge event indices in [from, to) (XTAL1 is parked low at idle).
inline std::vector<int> xtalRises(size_t from = 0, size_t to = (size_t)-1) {
  PinRef pin = logicalPin(kLpXtal);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  if (to > ev.size()) to = ev.size();
  bool prev = false;
  std::vector<int> rises;
  for (size_t i = from; i < to; i++) {
    if (ev[i].type != hosthal::EventType::PortWrite || ev[i].a != pin.port) continue;
    bool cur = (ev[i].b & pin.mask) != 0;
    if (cur && !prev) rises.push_back((int)i);
    prev = cur;
  }
  return rises;
}

inline bool isCommand(const XtalOp& op, uint8_t command) {
  return op.xa1 && !op.xa0 && op.data == command;
}
inline bool isAddress(const XtalOp& op, uint8_t address, bool high) {
  return !op.xa1 && !op.xa0 && op.bs1 == high && op.data == address;
}
inline bool isData(const XtalOp& op, uint8_t data, bool high) {
  return !op.xa1 && op.xa0 && op.bs1 == high && op.data == data;
}

// Fresh session in HVPP programming mode (fixture profile, RDY high, events cleared).
inline Session preparedPp(uint8_t rdyHigh = true) {
  Session s = cmdtest::fresh();
  s.currentMCUpackage = ATMEGAPROG_BARE_FIXTURE_PACKAGE;
  frontendInit();
  hosthal::clearEvents();
  driveRdy(rdyHigh != 0);
  std::vector<uint8_t> out =
      testutil::send(s, 0x10, {CMD_ENTER_PROGMODE_PP, 10, 0, 6, 0, 0, 0, 0});
  cmdtest::expectSimpleResponse(out, 0x10, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  hosthal::clearEvents();
  return s;
}

inline void expectFailedNoActivity(Session& s, uint8_t seq,
                            const std::vector<uint8_t>& body, uint8_t cmd) {
  hosthal::clearEvents();
  uint32_t addrBefore = s.STKP_address;
  std::vector<uint8_t> out = testutil::send(s, seq, body);
  cmdtest::expectSimpleResponse(out, seq, cmd, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, (int)cmd);
  CHECK(!cmdtest::hasHardwareActivity());
  CHECK_EQ(s.STKP_address, addrBefore);
}


}  // namespace hvpptest
