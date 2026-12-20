/*
  xprog_test_utils.h
  Shared helpers for the XPROG / TPI / PDI host tests: XPROG response framing
  assertions, no-activity checks, delay/event queries and frontend-agnostic
  XPROG adapter pin trace helpers.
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
#include "fake_tpi_target.h"

namespace xprogtest {

inline void expectXprog(const std::vector<uint8_t>& out, uint8_t seq,
                        uint8_t subcmd, uint8_t status,
                        const std::vector<uint8_t>& data = {}) {
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)testutil::frameSeq(out), (int)seq);
  std::vector<uint8_t> expected = {CMD_XPROG, subcmd, status};
  expected.insert(expected.end(), data.begin(), data.end());
  CHECK_BYTES_EQ(testutil::frameBody(out), expected);
}

inline void expectXprogNoActivity(Session& s, uint8_t seq,
                                  const std::vector<uint8_t>& body,
                                  uint8_t subcmd, uint8_t status) {
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(s, seq, body);
  expectXprog(out, seq, subcmd, status);
  CHECK(!cmdtest::hasHardwareActivity());
}

inline int countMs(uint32_t ms) {
  int n = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::DelayMs && e.a == ms) n++;
  }
  return n;
}

inline int countUs(uint32_t us) {
  int n = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::DelayUs && e.a == us) n++;
  }
  return n;
}

inline int findDelayMs(uint32_t ms, size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayMs && ev[i].a == ms) return (int)i;
  }
  return -1;
}

// Frontend-agnostic XPROG adapter pin helpers. On bare, VCC (19) and GND (20)
// are placeholders (no pin mapped); helpers report false/-1/no writes for them.
inline bool pinMapped(uint8_t logicalPin) {
  uint8_t port = 0;
  uint8_t mask = 0;
  return frontendLogicalPin(logicalPin, port, mask);
}

inline uint8_t adapterPort(uint8_t logicalPin) {
  return frontendPinPort(logicalPin);
}

inline uint8_t adapterMask(uint8_t logicalPin) {
  return frontendPinMask(logicalPin);
}

// Pin level after events[0..eventIndex-1] (initial false); -1 = all events.
inline bool pinLevelAt(int eventIndex, uint8_t logicalPin) {
  if (!pinMapped(logicalPin)) return false;
  const uint8_t port = adapterPort(logicalPin);
  const uint8_t mask = adapterMask(logicalPin);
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

inline int findPinWrite(uint8_t logicalPin, bool level, size_t from = 0) {
  if (!pinMapped(logicalPin)) return -1;
  const uint8_t port = adapterPort(logicalPin);
  const uint8_t mask = adapterMask(logicalPin);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::PortWrite && ev[i].a == port &&
        (((ev[i].b & mask) != 0) == level)) {
      return (int)i;
    }
  }
  return -1;
}

inline int countPinWrites(uint8_t logicalPin, bool level) {
  if (!pinMapped(logicalPin)) return 0;
  const uint8_t port = adapterPort(logicalPin);
  const uint8_t mask = adapterMask(logicalPin);
  int n = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::PortWrite && e.a == port &&
        (((e.b & mask) != 0) == level)) {
      n++;
    }
  }
  return n;
}

inline bool pinDdrBit(uint8_t logicalPin) {
  if (!pinMapped(logicalPin)) return false;
  return (hosthal::ddrReg(adapterPort(logicalPin)) &
          adapterMask(logicalPin)) != 0;
}

// Fresh helper: set XPROG mode TPI, attach the fake target, ENTER TPI and
// check the OK response. Caller starts from cmdtest::fresh().
inline void enterTpi(Session& s, FakeTpiTarget& target, uint8_t seq = 0x10) {
  std::vector<uint8_t> out =
      testutil::send(s, seq, {CMD_XPROG_SETMODE, XPRG_MODE_TPI});
  cmdtest::expectSimpleResponse(out, seq, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  target.attach();
  out = testutil::send(s, (uint8_t)(seq + 1),
                       {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, (uint8_t)(seq + 1), XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
}

}  // namespace xprogtest
