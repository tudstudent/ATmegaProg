/*
  hvsp_test_utils.h
  Shared helpers for the HVSP completeness tests: package-4 (ATtiny84) pin
  mapping, event/delay/pin trace queries, failed/no-activity assertions,
  ENTER helper and fake-target transfer checks.
*/

#pragma once

#include <utility>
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

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
#include "fake_hvsp_target.h"
#endif

namespace hvsptest {

// Package-4 (ATtiny84) HVSP logical pins on the shield frontend.
const uint8_t kHvspPackage = 4;
const uint8_t kSciPin = 2;
const uint8_t kSdiPin = 7;
const uint8_t kSiiPin = 34;
const uint8_t kSdoPin = 35;
const uint8_t kPen2Pin = 37;
const uint8_t kPen1Pin = 38;
const uint8_t kPen0Pin = 39;
const uint8_t kVccPin = 1;
const uint8_t kResetPin = 4;
const uint8_t kGndPin = 40;

inline std::vector<uint8_t> enterBody(uint8_t stabDelay, uint8_t cmdexeDelay,
                                      uint8_t syncCycles, uint8_t latchCycles,
                                      uint8_t toggleVtg, uint8_t powerOffDelay,
                                      uint8_t resetDelayMs,
                                      uint8_t resetDelayUs,
                                      uint8_t cmd = CMD_ENTER_PROGMODE_HVSP) {
  return {cmd, stabDelay, cmdexeDelay, syncCycles, latchCycles, toggleVtg,
          powerOffDelay, resetDelayMs, resetDelayUs};
}

inline std::vector<uint8_t> enterBodyDefault() {
  return enterBody(0, 0, 0, 0, 0, 0, 0, 0);
}

inline void expectFailedNoActivity(Session& s, uint8_t seq,
                                   const std::vector<uint8_t>& body,
                                   uint8_t cmd = 0) {
  if (cmd == 0 && !body.empty()) cmd = body[0];
  hosthal::clearEvents();
  const uint32_t addrBefore = s.STKP_address;
  std::vector<uint8_t> out = testutil::send(s, seq, body);
  cmdtest::expectSimpleResponse(out, seq, cmd, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, (int)cmd);
  CHECK(!cmdtest::hasHardwareActivity());
  CHECK_EQ(s.STKP_address, addrBefore);
}

inline void expectToutNoActivity(Session& s, uint8_t seq,
                                 const std::vector<uint8_t>& body,
                                 uint8_t cmd) {
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(s, seq, body);
  cmdtest::expectSimpleResponse(out, seq, cmd, STATUS_CMD_TOUT);
  CHECK_EQ((int)s.STKError, (int)cmd);
  CHECK(!cmdtest::hasHardwareActivity());
}

inline void expectRdyTout(Session& s, uint8_t seq,
                          const std::vector<uint8_t>& body, uint8_t cmd = 0) {
  if (cmd == 0 && !body.empty()) cmd = body[0];
  std::vector<uint8_t> out = testutil::send(s, seq, body);
  cmdtest::expectSimpleResponse(out, seq, cmd, STATUS_RDY_BSY_TOUT);
  CHECK_EQ((int)s.STKError, (int)cmd);
}

inline int findDelayMs(uint32_t ms, size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayMs && ev[i].a == ms) {
      return (int)i;
    }
  }
  return -1;
}

inline int findDelayUs(uint32_t us, size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayUs && ev[i].a == us) {
      return (int)i;
    }
  }
  return -1;
}

inline int countDelayMs() {
  int n = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::DelayMs) n++;
  }
  return n;
}

inline int countDelayUs(uint32_t us, size_t from = 0) {
  int n = 0;
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayUs && ev[i].a == us) n++;
  }
  return n;
}

inline int findDigitalWrite(uint8_t pin, uint8_t level, size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DigitalWrite && ev[i].a == pin &&
        ev[i].b == level) {
      return (int)i;
    }
  }
  return -1;
}

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

inline void enterHvsp(Session& s, FakeHvspTarget* target = 0,
                      uint8_t seq = 0x10) {
  s.currentMCUpackage = kHvspPackage;
  frontendInit();
  std::vector<uint8_t> out = testutil::send(s, seq, enterBodyDefault());
  cmdtest::expectSimpleResponse(out, seq, CMD_ENTER_PROGMODE_HVSP,
                                STATUS_CMD_OK);
  hosthal::clearEvents();
  if (target) target->attach();
}

inline void enterHvspBody(Session& s, const std::vector<uint8_t>& body,
                          uint8_t seq = 0x10) {
  s.currentMCUpackage = kHvspPackage;
  frontendInit();
  std::vector<uint8_t> out = testutil::send(s, seq, body);
  cmdtest::expectSimpleResponse(out, seq, body[0], STATUS_CMD_OK);
}

inline void logicalPinRef(uint8_t lp, uint8_t& port, uint8_t& mask) {
  port = shieldPort(lp);
  mask = (uint8_t)(1u << (lp & 7));
}

inline bool pinDdrBit(uint8_t lp) {
  uint8_t port, mask;
  logicalPinRef(lp, port, mask);
  return (hosthal::ddrReg(port) & mask) != 0;
}

inline bool pinLevelAt(int eventIndex, uint8_t lp) {
  uint8_t port, mask;
  logicalPinRef(lp, port, mask);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  int limit = eventIndex < 0 ? (int)ev.size() : eventIndex;
  if (limit > (int)ev.size()) limit = (int)ev.size();
  bool level = false;
  for (int i = 0; i < limit; i++) {
    if (ev[i].type == hosthal::EventType::PortWrite && ev[i].a == port) {
      level = (ev[i].b & mask) != 0;
    }
  }
  return level;
}

inline int findPinWrite(uint8_t lp, bool level, size_t from = 0,
                        size_t to = (size_t)-1) {
  uint8_t port, mask;
  logicalPinRef(lp, port, mask);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  if (to > ev.size()) to = ev.size();
  for (size_t i = from; i < to; i++) {
    if (ev[i].type == hosthal::EventType::PortWrite && ev[i].a == port &&
        (((ev[i].b & mask) != 0) == level)) {
      return (int)i;
    }
  }
  return -1;
}

// Real edges only (whole-port snapshots may carry the same level on writes
// for other pins).
inline int findPinEdge(uint8_t lp, bool level, size_t from = 0,
                       size_t to = (size_t)-1, bool initial = false) {
  uint8_t port, mask;
  logicalPinRef(lp, port, mask);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  if (to > ev.size()) to = ev.size();
  bool prev = initial;
  for (size_t i = 0; i < from && i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::PortWrite && ev[i].a == port) {
      prev = (ev[i].b & mask) != 0;
    }
  }
  for (size_t i = from; i < to; i++) {
    if (ev[i].type != hosthal::EventType::PortWrite || ev[i].a != port) {
      continue;
    }
    const bool cur = (ev[i].b & mask) != 0;
    if (cur != prev && cur == level) return (int)i;
    prev = cur;
  }
  return -1;
}

inline int countPinEdges(uint8_t lp, bool level) {
  uint8_t port, mask;
  logicalPinRef(lp, port, mask);
  bool prev = false;
  int n = 0;
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = 0; i < ev.size(); i++) {
    if (ev[i].type != hosthal::EventType::PortWrite || ev[i].a != port) {
      continue;
    }
    const bool cur = (ev[i].b & mask) != 0;
    if (cur != prev && cur == level) n++;
    prev = cur;
  }
  return n;
}

inline bool allShieldPinsInput() {
  return hosthal::ddrReg(HAL_PORTF) == 0 &&
         hosthal::ddrReg(HAL_PORTK) == 0 &&
         hosthal::ddrReg(HAL_PORTL) == 0 &&
         hosthal::ddrReg(HAL_PORTC) == 0 &&
         hosthal::ddrReg(HAL_PORTA) == 0 &&
         hosthal::ddrReg(HAL_PORTB) == 0;
}

typedef FakeHvspTarget::Xfer Xfer;
inline Xfer x(uint8_t data, uint8_t instr) { return Xfer(data, instr); }

inline void expectTransfers(const FakeHvspTarget& target,
                            const std::vector<Xfer>& expected) {
  const std::vector<Xfer>& actual = target.transfers();
  CHECK_EQ(actual.size(), expected.size());
  const size_t n = actual.size() < expected.size() ? actual.size()
                                                   : expected.size();
  for (size_t i = 0; i < n; i++) {
    CHECK_EQ((int)actual[i].first, (int)expected[i].first);
    CHECK_EQ((int)actual[i].second, (int)expected[i].second);
  }
}

#endif  // SHIELD

}  // namespace hvsptest
