/*
  isp_test_utils.h
  Shared helpers for the ISP protocol test suites: fake SPI/delay event
  queries, response-body assertions, no-activity failure checks and the
  shield prepared-ISP session helpers.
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

namespace isptest {

// Collected MOSI bytes of all SpiTransfer events since the last clearEvents().
inline std::vector<uint8_t> spiMosi() {
  std::vector<uint8_t> out;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::SpiTransfer) out.push_back((uint8_t)e.a);
  }
  return out;
}

inline int countSpiTransfers() {
  int n = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::SpiTransfer) n++;
  }
  return n;
}

inline int countDelayMs() {
  int n = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::DelayMs) n++;
  }
  return n;
}

inline int countDelayUs(uint32_t us) {
  int n = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::DelayUs && e.a == us) n++;
  }
  return n;
}

inline int findDelayMs(uint32_t ms) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = 0; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayMs && ev[i].a == ms) return (int)i;
  }
  return -1;
}

inline int lastSpiEventIndex() {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (int i = (int)ev.size() - 1; i >= 0; i--) {
    if (ev[i].type == hosthal::EventType::SpiTransfer) return i;
  }
  return -1;
}

// Poll timeouts use halMillis() (1 ms granularity): the wait expires on the
// first millisecond tick >= timeoutMs, so elapsedUs is in [target-999, target]
// and matches countDelayUs(10) * 10.
inline void expectTimeoutWindow(uint64_t elapsedUs, uint32_t timeoutMs) {
  const uint64_t target = (uint64_t)timeoutMs * 1000;
  CHECK(elapsedUs <= target);
  CHECK(elapsedUs + 999 >= target);
  CHECK_EQ((int)countDelayUs(10), (int)(elapsedUs / 10));
}

inline void expectBody(const std::vector<uint8_t>& out, uint8_t seq,
                       const std::vector<uint8_t>& body) {
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)testutil::frameSeq(out), (int)seq);
  CHECK_BYTES_EQ(testutil::frameBody(out), body);
}

inline void expectIspFailedNoActivity(Session& s, uint8_t seq,
                                      const std::vector<uint8_t>& body,
                                      uint8_t cmd) {
  hosthal::clearEvents();
  uint32_t addrBefore = s.STKP_address;
  std::vector<uint8_t> out = testutil::send(s, seq, body);
  CHECK(testutil::frameIsValid(out));
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{cmd, STATUS_CMD_FAILED}));
  CHECK_EQ((int)s.STKError, (int)cmd);
  CHECK(!cmdtest::hasHardwareActivity());
  CHECK_EQ(s.STKP_address, addrBefore);
}

// Fresh session in ISP mode via IDC06-style hardware SPI, with the enter
// transaction cleared from the event trace. On shield package 0 selects the
// IDC06 connector; on bare the direct D50-D53 header is always used.
inline Session preparedIsp(uint8_t timeoutMs = 200) {
  Session s = cmdtest::fresh();
  s.currentMCUpackage = 0;
  // Select AVR068 duration 0 (1.8432 MHz requested -> 1 MHz hardware SPI
  // divider) so the direct IDC06/bare path uses halSpiTransfer() in tests.
  std::vector<uint8_t> out = testutil::send(
      s, 0x0F, {CMD_SET_PARAMETER, PARAM_SCK_DURATION, 0});
  cmdtest::expectSimpleResponse(out, 0x0F, CMD_SET_PARAMETER, STATUS_CMD_OK);
  hosthal::setSpiFixedResponse(0x53);
  out = testutil::send(
      s, 0x10,
      {CMD_ENTER_PROGMODE_ISP, timeoutMs, 0, 0, 2, 0, 0x53, 3,
       0xAC, 0x53, 0x00, 0x00});
  cmdtest::expectSimpleResponse(out, 0x10, CMD_ENTER_PROGMODE_ISP,
                                STATUS_CMD_OK);
  hosthal::clearEvents();
  return s;
}

inline void loadAddr(Session& s, uint32_t addr) {
  std::vector<uint8_t> body = {
      CMD_LOAD_ADDRESS, (uint8_t)((addr >> 24) & 0xFF),
      (uint8_t)((addr >> 16) & 0xFF), (uint8_t)((addr >> 8) & 0xFF),
      (uint8_t)(addr & 0xFF)};
  std::vector<uint8_t> out = testutil::send(s, 0x7F, body);
  cmdtest::expectSimpleResponse(out, 0x7F, CMD_LOAD_ADDRESS, STATUS_CMD_OK);
}

inline int countTxWithCommand(uint8_t cmd) {
  int n = 0;
  const std::vector<uint8_t> m = spiMosi();
  for (size_t i = 0; i + 3 < m.size(); i += 4) {
    if (m[i] == cmd) n++;
  }
  return n;
}

}  // namespace isptest
