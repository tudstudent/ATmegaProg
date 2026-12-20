/*
  test_isp_protocol.cpp
  ISP protocol validation / completeness tests:
  - bare build rejects every ISP command with STATUS_CMD_FAILED and no activity;
  - shield gating (all ISP data/control commands incl. LEAVE require progMode
    ISP), body validation before any pin/SPI activity, pollIndex 1..4 checks;
  - ScratchMonkey-parity extended address (0x4D), flash word pairs, EEPROM
    byte transfers, page commit at start address, mode-bit termination mapping
    (timed delay / value poll / RDY-BSY poll with bounded timeouts), chip erase
    delay vs poll, read memory bounds/order, fuse/lock/signature/osccal
    pollIndex response selection, SPI_MULTI bounded rxStart/extra zero clocks,
    and shield UI signature helpers.
*/

#include <vector>

#include "V2commands.h"
#include "config.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
#include "protocol/commands.h"
#endif
#include "test_runner.h"
#include "commands_test_utils.h"

using cmdtest::expectSimpleResponse;
using cmdtest::fresh;
using cmdtest::hasHardwareActivity;

namespace {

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
  CHECK(!hasHardwareActivity());
  CHECK_EQ(s.STKP_address, addrBefore);
}

}  // namespace

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560

TEST_CASE(isp_bare_rejects_all_commands_without_activity) {
  Session s = fresh();
  const std::vector<std::vector<uint8_t> > cases = {
      {CMD_ENTER_PROGMODE_ISP, 200, 100, 25, 32, 0, 0x53, 3, 0xAC, 0x53, 0, 0},
      {CMD_LEAVE_PROGMODE_ISP},
      {CMD_CHIP_ERASE_ISP, 1, 0, 0xAC, 0x80, 0, 0},
      {CMD_PROGRAM_FLASH_ISP, 0, 2, 0x81, 5, 0x40, 0x4C, 0x20, 0xFF, 0xFF,
       0x11, 0x22},
      {CMD_READ_FLASH_ISP, 0, 2, 0x20},
      {CMD_PROGRAM_EEPROM_ISP, 0, 1, 0x81, 5, 0xC1, 0xC2, 0xA0, 0xFF, 0xFF,
       0x11},
      {CMD_READ_EEPROM_ISP, 0, 1, 0xA0},
      {CMD_PROGRAM_FUSE_ISP, 0xAC, 0x80, 0, 0},
      {CMD_READ_FUSE_ISP, 3, 0x30, 0, 0, 0},
      {CMD_PROGRAM_LOCK_ISP, 0xAC, 0xE0, 0, 0},
      {CMD_READ_LOCK_ISP, 3, 0x58, 0, 0, 0},
      {CMD_READ_SIGNATURE_ISP, 3, 0x30, 0, 1, 0},
      {CMD_READ_OSCCAL_ISP, 3, 0x38, 0, 0, 0},
      {CMD_SPI_MULTI, 1, 1, 0, 0x55},
  };
  uint8_t seq = 0x40;
  for (const std::vector<uint8_t>& body : cases) {
    hosthal::clearEvents();
    std::vector<uint8_t> out = testutil::send(s, seq, body);
    uint8_t cmd = body[0];
    CHECK(testutil::frameIsValid(out));
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{cmd, STATUS_CMD_FAILED}));
    CHECK_EQ((int)s.STKError, (int)cmd);
    CHECK(!hasHardwareActivity());
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
    CHECK_EQ(s.targetISP, false);
    seq++;
  }
  CHECK_EQ(hosthal::spiBeginCount(), 0);
  CHECK(hosthal::spiMosiLog().empty());
}

#endif  // ATMEGAPROG_FRONTEND_BARE_MEGA2560

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

namespace {

inline Session preparedIsp(uint8_t timeoutMs = 200) {
  Session s = fresh();
  s.currentMCUpackage = 0;  // no ZIF package -> IDC06 hardware SPI
  hosthal::setSpiFixedResponse(0x53);
  std::vector<uint8_t> out = testutil::send(
      s, 0x10,
      {CMD_ENTER_PROGMODE_ISP, timeoutMs, 0, 0, 2, 0, 0x53, 3,
       0xAC, 0x53, 0x00, 0x00});
  expectSimpleResponse(out, 0x10, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
  hosthal::clearEvents();
  return s;
}

inline void loadAddr(Session& s, uint32_t addr) {
  std::vector<uint8_t> body = {
      CMD_LOAD_ADDRESS, (uint8_t)((addr >> 24) & 0xFF),
      (uint8_t)((addr >> 16) & 0xFF), (uint8_t)((addr >> 8) & 0xFF),
      (uint8_t)(addr & 0xFF)};
  std::vector<uint8_t> out = testutil::send(s, 0x7F, body);
  expectSimpleResponse(out, 0x7F, CMD_LOAD_ADDRESS, STATUS_CMD_OK);
}

inline int countTxWithCommand(uint8_t cmd) {
  int n = 0;
  const std::vector<uint8_t> m = spiMosi();
  for (size_t i = 0; i + 3 < m.size(); i += 4) {
    if (m[i] == cmd) n++;
  }
  return n;
}

}  // namespace

TEST_CASE(isp_commands_require_isp_progmode) {
  const std::vector<std::vector<uint8_t> > cases = {
      {CMD_LEAVE_PROGMODE_ISP},
      {CMD_CHIP_ERASE_ISP, 0, 0, 0, 0, 0, 0},
      {CMD_PROGRAM_FLASH_ISP, 0, 2, 0x81, 5, 0x40, 0x4C, 0x20, 0xFF, 0xFF,
       0x11, 0x22},
      {CMD_READ_FLASH_ISP, 0, 2, 0x20},
      {CMD_PROGRAM_EEPROM_ISP, 0, 1, 0x81, 5, 0xC1, 0xC2, 0xA0, 0xFF, 0xFF,
       0x11},
      {CMD_READ_EEPROM_ISP, 0, 1, 0xA0},
      {CMD_PROGRAM_FUSE_ISP, 0xAC, 0x80, 0, 0},
      {CMD_READ_FUSE_ISP, 3, 0x30, 0, 0, 0},
      {CMD_PROGRAM_LOCK_ISP, 0xAC, 0xE0, 0, 0},
      {CMD_READ_LOCK_ISP, 3, 0x58, 0, 0, 0},
      {CMD_READ_SIGNATURE_ISP, 3, 0x30, 0, 1, 0},
      {CMD_READ_OSCCAL_ISP, 3, 0x38, 0, 0, 0},
      {CMD_SPI_MULTI, 1, 1, 0, 0x55},
  };
  for (int mode = 0; mode < 2; mode++) {
    Session s = fresh();
    s.STKP_address = 0x1234;
    if (mode == 1) s.progMode = STK_PROGMODE_HVPP;
    uint8_t seq = 0x20;
    for (const std::vector<uint8_t>& body : cases) {
      expectIspFailedNoActivity(s, seq++, body, body[0]);
      CHECK_EQ((int)s.progMode,
               mode == 1 ? (int)STK_PROGMODE_HVPP : (int)STK_PROGMODE_NONE);
    }
  }
}

TEST_CASE(isp_enter_body_validation) {
  for (size_t len = 1; len <= 11; len++) {
    Session s = fresh();
    std::vector<uint8_t> body(len, 0);
    body[0] = CMD_ENTER_PROGMODE_ISP;
    hosthal::clearEvents();
    std::vector<uint8_t> out = testutil::send(s, (uint8_t)(0x30 + len), body);
    CHECK(testutil::frameIsValid(out));
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{CMD_ENTER_PROGMODE_ISP,
                                         STATUS_CMD_FAILED}));
    CHECK_EQ((int)s.STKError, CMD_ENTER_PROGMODE_ISP);
    CHECK(!hasHardwareActivity());
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
    CHECK_EQ(s.targetISP, false);
    CHECK_EQ(hosthal::spiBeginCount(), 0);
  }
}

TEST_CASE(isp_malformed_and_truncated_bodies_rejected) {
  Session s = preparedIsp();
  s.STKP_address = 0x5678;
  uint8_t seq = 0x40;

  // CHIP_ERASE_ISP needs >= 7 bytes.
  const std::vector<uint8_t> erase = {CMD_CHIP_ERASE_ISP, 1, 0, 0xAC, 0x80, 0, 0};
  for (size_t len = 1; len < 7; len++) {
    std::vector<uint8_t> b(erase.begin(), erase.begin() + len);
    expectIspFailedNoActivity(s, seq++, b, CMD_CHIP_ERASE_ISP);
  }

  // PROGRAM_FLASH_ISP needs >= 10, even size, 10+size <= msgLength.
  const std::vector<uint8_t> pfl = {
      CMD_PROGRAM_FLASH_ISP, 0, 2, 0x81, 5, 0x40, 0x4C, 0x20, 0xFF, 0xFF,
      0x11, 0x22};
  for (size_t len = 1; len < 10; len++) {
    std::vector<uint8_t> b(pfl.begin(), pfl.begin() + len);
    expectIspFailedNoActivity(s, seq++, b, CMD_PROGRAM_FLASH_ISP);
  }
  expectIspFailedNoActivity(
      s, seq++,
      {CMD_PROGRAM_FLASH_ISP, 0, 3, 0x81, 5, 0x40, 0x4C, 0x20, 0xFF, 0xFF,
       0x11, 0x22, 0x33},
      CMD_PROGRAM_FLASH_ISP);  // odd size
  expectIspFailedNoActivity(
      s, seq++,
      {CMD_PROGRAM_FLASH_ISP, 0, 4, 0x81, 5, 0x40, 0x4C, 0x20, 0xFF, 0xFF,
       0x11, 0x22},
      CMD_PROGRAM_FLASH_ISP);  // truncated data

  // READ_FLASH_ISP needs >= 4, even size <= 272.
  expectIspFailedNoActivity(s, seq++, {CMD_READ_FLASH_ISP}, CMD_READ_FLASH_ISP);
  expectIspFailedNoActivity(s, seq++, {CMD_READ_FLASH_ISP, 0}, CMD_READ_FLASH_ISP);
  expectIspFailedNoActivity(s, seq++, {CMD_READ_FLASH_ISP, 0, 2}, CMD_READ_FLASH_ISP);
  expectIspFailedNoActivity(s, seq++, {CMD_READ_FLASH_ISP, 0, 1, 0x20},
                            CMD_READ_FLASH_ISP);  // odd
  expectIspFailedNoActivity(s, seq++, {CMD_READ_FLASH_ISP, 0x01, 0x12, 0x20},
                            CMD_READ_FLASH_ISP);  // 274 > 272

  // PROGRAM_EEPROM_ISP needs >= 10 and 10+size <= msgLength.
  const std::vector<uint8_t> pep = {
      CMD_PROGRAM_EEPROM_ISP, 0, 1, 0x81, 5, 0xC1, 0xC2, 0xA0, 0xFF, 0xFF,
      0x11};
  for (size_t len = 1; len < 10; len++) {
    std::vector<uint8_t> b(pep.begin(), pep.begin() + len);
    expectIspFailedNoActivity(s, seq++, b, CMD_PROGRAM_EEPROM_ISP);
  }
  expectIspFailedNoActivity(
      s, seq++,
      {CMD_PROGRAM_EEPROM_ISP, 0, 4, 0x81, 5, 0xC1, 0xC2, 0xA0, 0xFF, 0xFF,
       0x11, 0x22},
      CMD_PROGRAM_EEPROM_ISP);  // truncated data

  // READ_EEPROM_ISP needs >= 4 and size <= 272.
  expectIspFailedNoActivity(s, seq++, {CMD_READ_EEPROM_ISP}, CMD_READ_EEPROM_ISP);
  expectIspFailedNoActivity(s, seq++, {CMD_READ_EEPROM_ISP, 0, 1},
                            CMD_READ_EEPROM_ISP);
  expectIspFailedNoActivity(s, seq++, {CMD_READ_EEPROM_ISP, 0x01, 0x12, 0xA0},
                            CMD_READ_EEPROM_ISP);

  // PROGRAM_FUSE_ISP / PROGRAM_LOCK_ISP need >= 5.
  const std::vector<uint8_t> pf = {CMD_PROGRAM_FUSE_ISP, 0xAC, 0x80, 0, 0};
  const std::vector<uint8_t> pl = {CMD_PROGRAM_LOCK_ISP, 0xAC, 0xE0, 0, 0};
  for (size_t len = 1; len < 5; len++) {
    expectIspFailedNoActivity(s, seq++,
                              std::vector<uint8_t>(pf.begin(), pf.begin() + len),
                              CMD_PROGRAM_FUSE_ISP);
    expectIspFailedNoActivity(s, seq++,
                              std::vector<uint8_t>(pl.begin(), pl.begin() + len),
                              CMD_PROGRAM_LOCK_ISP);
  }

  // READ_FUSE/LOCK/SIGNATURE/OSCCAL need >= 6 and pollIndex 1..4.
  const uint8_t readCmds[4] = {CMD_READ_FUSE_ISP, CMD_READ_LOCK_ISP,
                               CMD_READ_SIGNATURE_ISP, CMD_READ_OSCCAL_ISP};
  for (int c = 0; c < 4; c++) {
    const uint8_t cmd = readCmds[c];
    const std::vector<uint8_t> valid = {cmd, 3, 0x30, 0, 0, 0};
    for (size_t len = 1; len < 6; len++) {
      expectIspFailedNoActivity(
          s, seq++, std::vector<uint8_t>(valid.begin(), valid.begin() + len),
          cmd);
    }
    for (uint8_t pollIndex : {0, 5, 0xFF}) {
      expectIspFailedNoActivity(s, seq++, {cmd, pollIndex, 0x30, 0, 0, 0}, cmd);
    }
  }

  // SPI_MULTI needs >= 4, 4+numTX bytes, rxStart <= numTX.
  expectIspFailedNoActivity(s, seq++, {CMD_SPI_MULTI}, CMD_SPI_MULTI);
  expectIspFailedNoActivity(s, seq++, {CMD_SPI_MULTI, 1, 1}, CMD_SPI_MULTI);
  expectIspFailedNoActivity(s, seq++, {CMD_SPI_MULTI, 3, 1, 0, 0xAA},
                            CMD_SPI_MULTI);  // truncated TX
  expectIspFailedNoActivity(s, seq++, {CMD_SPI_MULTI, 2, 1, 3, 0xAA, 0xBB},
                            CMD_SPI_MULTI);  // rxStart > numTX
  expectIspFailedNoActivity(s, seq++, {CMD_SPI_MULTI, 0, 1, 1}, CMD_SPI_MULTI);

  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_ISP);
  CHECK_EQ(s.STKP_address, (uint32_t)0x5678);
}

TEST_CASE(isp_chip_erase_delay_and_poll) {
  // method 0: send command bytes 3..6, delay eraseDelay ms.
  Session s = preparedIsp();
  hosthal::setSpiFixedResponse(0xFF);
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(
      s, 0x50, {CMD_CHIP_ERASE_ISP, 5, 0, 0xAC, 0x80, 0x00, 0x00});
  expectBody(out, 0x50, {CMD_CHIP_ERASE_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m1 = {0xAC, 0x80, 0x00, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m1);
  CHECK_EQ(countDelayMs(), 1);
  CHECK(findDelayMs(5) >= 0);

  // method 0 with eraseDelay 0: no ms delay, still OK.
  s = preparedIsp();
  hosthal::clearEvents();
  out = testutil::send(s, 0x51, {CMD_CHIP_ERASE_ISP, 0, 0, 0xAC, 0x80, 0, 0});
  expectBody(out, 0x51, {CMD_CHIP_ERASE_ISP, STATUS_CMD_OK});
  CHECK_EQ(countDelayMs(), 0);

  // method 1: poll 0xF0 until nonzero; ready on first poll (eraseDelay 0
  // must not cause a false timeout).
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x01);
  hosthal::clearEvents();
  out = testutil::send(s, 0x52, {CMD_CHIP_ERASE_ISP, 0, 1, 0xAC, 0x80, 0, 0});
  expectBody(out, 0x52, {CMD_CHIP_ERASE_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m2 = {0xAC, 0x80, 0, 0, 0xF0, 0, 0, 0};
  CHECK_BYTES_EQ(spiMosi(), m2);
  CHECK_EQ(countDelayMs(), 0);
  CHECK_EQ(countDelayUs(10), 0);

  // method 1: busy (0) once, then ready (nonzero); one 10 us poll gap.
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x01);
  hosthal::queueSpiResponse(std::vector<uint8_t>(8, 0));  // cmd + poll1 busy
  hosthal::clearEvents();
  out = testutil::send(s, 0x53, {CMD_CHIP_ERASE_ISP, 0, 1, 0xAC, 0x80, 0, 0});
  expectBody(out, 0x53, {CMD_CHIP_ERASE_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m3 = {0xAC, 0x80, 0, 0, 0xF0, 0, 0, 0,
                                   0xF0, 0, 0, 0};
  CHECK_BYTES_EQ(spiMosi(), m3);
  CHECK_EQ(countDelayUs(10), 1);
  CHECK_EQ(countDelayMs(), 0);

  // method 1 timeout: fixed 0x00 -> 100 ms bounded poll, RDY_BSY_TOUT.
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x00);
  hosthal::clearEvents();
  uint64_t t0 = hosthal::nowUs();
  out = testutil::send(s, 0x54, {CMD_CHIP_ERASE_ISP, 0, 1, 0xAC, 0x80, 0, 0});
  uint64_t elapsed = hosthal::nowUs() - t0;
  expectSimpleResponse(out, 0x54, CMD_CHIP_ERASE_ISP, STATUS_RDY_BSY_TOUT);
  CHECK_EQ((int)s.STKError, CMD_CHIP_ERASE_ISP);
  expectTimeoutWindow(elapsed, 100);
  CHECK_EQ(countSpiTransfers(), 4 + ((int)(elapsed / 10) + 1) * 4);
}

TEST_CASE(isp_extended_address_and_program_read_order) {
  // READ_FLASH at word address 0x00010000 -> extended address 0x4D,
  // normalized high bytes 0x8181 (STKP_address 0x81810000 low16 = 0).
  Session s = preparedIsp();
  hosthal::setSpiFixedResponse(0x5A);
  loadAddr(s, 0x00010000u);
  CHECK_EQ(s.STKP_address, (uint32_t)0x00010000);
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0x60, {CMD_READ_FLASH_ISP, 0x00, 0x04, 0x20});
  expectBody(out, 0x60, {CMD_READ_FLASH_ISP, STATUS_CMD_OK, 0x5A, 0x5A,
                         0x5A, 0x5A, STATUS_CMD_OK});
  const std::vector<uint8_t> m1 = {
      0x4D, 0x00, 0x01, 0x00,
      0x20, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00,
      0x20, 0x00, 0x01, 0x00, 0x28, 0x00, 0x01, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m1);
  CHECK_EQ(s.STKP_address, (uint32_t)0x81810002);

  // Crossing 0xFFFF -> 0x10000 during the loop: no mid-loop 0x4D
  // (ScratchMonkey loads extended address once at start).
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x33);
  loadAddr(s, 0x0000FFFFu);
  hosthal::clearEvents();
  out = testutil::send(s, 0x61, {CMD_READ_FLASH_ISP, 0x00, 0x04, 0x20});
  expectBody(out, 0x61, {CMD_READ_FLASH_ISP, STATUS_CMD_OK, 0x33, 0x33,
                         0x33, 0x33, STATUS_CMD_OK});
  const std::vector<uint8_t> m2 = {
      0x20, 0xFF, 0xFF, 0x00, 0x28, 0xFF, 0xFF, 0x00,
      0x20, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m2);
  CHECK_EQ(s.STKP_address, (uint32_t)0x00010001);

  // READ_EEPROM at 0x00010000: extended address + one transfer per byte.
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x44);
  loadAddr(s, 0x00010000u);
  hosthal::clearEvents();
  out = testutil::send(s, 0x62, {CMD_READ_EEPROM_ISP, 0x00, 0x02, 0xA0});
  expectBody(out, 0x62, {CMD_READ_EEPROM_ISP, STATUS_CMD_OK, 0x44, 0x44,
                          STATUS_CMD_OK});
  const std::vector<uint8_t> m3 = {
      0x4D, 0x00, 0x01, 0x00,
      0xA0, 0x00, 0x00, 0x00,
      0xA0, 0x00, 0x01, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m3);
  CHECK_EQ(s.STKP_address, (uint32_t)0x81810002);

  // PROGRAM_FLASH page mode at 0x00010000: extended address, word pairs at
  // same address, commit cmd2 at captured start address.
  s = preparedIsp();
  loadAddr(s, 0x00010000u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x63,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x04, 0x81, 5, 0x40, 0x4C, 0x20,
       0xFF, 0xFF, 0x11, 0x22, 0x33, 0x44});
  expectBody(out, 0x63, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m4 = {
      0x4D, 0x00, 0x01, 0x00,
      0x40, 0x00, 0x00, 0x11, 0x48, 0x00, 0x00, 0x22,
      0x40, 0x00, 0x01, 0x33, 0x48, 0x00, 0x01, 0x44,
      0x4C, 0x00, 0x00, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m4);
  CHECK_EQ(s.STKP_address, (uint32_t)0x81810002);

  // PROGRAM_EEPROM page mode at 0x00010000: 0x4D, byte transfers, commit.
  s = preparedIsp();
  loadAddr(s, 0x00010000u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x64,
      {CMD_PROGRAM_EEPROM_ISP, 0x00, 0x02, 0x81, 5, 0xC1, 0xC2, 0xA0,
       0xFF, 0xFF, 0x5A, 0xA5});
  expectBody(out, 0x64, {CMD_PROGRAM_EEPROM_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m5 = {
      0x4D, 0x00, 0x01, 0x00,
      0xC1, 0x00, 0x00, 0x5A, 0xC1, 0x00, 0x01, 0xA5,
      0xC2, 0x00, 0x00, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m5);
  CHECK_EQ(s.STKP_address, (uint32_t)0x81810002);

  // Mirrored high bits already matching (0x0101): no 0x4D, address kept.
  s = preparedIsp();
  loadAddr(s, 0x01010000u);
  hosthal::clearEvents();
  out = testutil::send(s, 0x65, {CMD_READ_EEPROM_ISP, 0x00, 0x01, 0xA0});
  CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{
                                0xA0, 0x00, 0x00, 0x00}));
  CHECK_EQ(s.STKP_address, (uint32_t)0x01010001);
}

TEST_CASE(isp_program_flash_sequences_modes_and_commit_address) {
  // Page mode commit uses captured start address (0x00FF), not the advanced
  // address (0x0101); words at 0x00FF and 0x0100 cross the low-byte boundary.
  Session s = preparedIsp();
  loadAddr(s, 0x000000FFu);
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(
      s, 0x70,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x04, 0x81, 5, 0x40, 0x4C, 0x20,
       0xFF, 0xFF, 0x11, 0x22, 0x33, 0x44});
  expectBody(out, 0x70, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m1 = {
      0x40, 0x00, 0xFF, 0x11, 0x48, 0x00, 0xFF, 0x22,
      0x40, 0x01, 0x00, 0x33, 0x48, 0x01, 0x00, 0x44,
      0x4C, 0x00, 0xFF, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m1);
  CHECK_EQ(s.STKP_address, (uint32_t)0x101);
  CHECK_EQ(countDelayMs(), 0);

  // Page load only (mode bit0=1, bit7=0): no commit and no termination even
  // if page-mode termination bits are set (mode 0x11 has bit4 timed delay).
  s = preparedIsp();
  loadAddr(s, 0x00000020u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x71,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x04, 0x11, 5, 0x40, 0x4C, 0x20,
       0xFF, 0xFF, 0x11, 0x22, 0x33, 0x44});
  expectBody(out, 0x71, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m2 = {
      0x40, 0x00, 0x20, 0x11, 0x48, 0x00, 0x20, 0x22,
      0x40, 0x00, 0x21, 0x33, 0x48, 0x00, 0x21, 0x44};
  CHECK_BYTES_EQ(spiMosi(), m2);
  CHECK_EQ(s.STKP_address, (uint32_t)0x22);
  CHECK_EQ(countDelayMs(), 0);

  // Page write + timed delay (mode 0x91 -> commit, mode>>3=0x12 -> bit1).
  s = preparedIsp();
  loadAddr(s, 0x00000030u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x72,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x04, 0x91, 6, 0x40, 0x4C, 0x20,
       0xFF, 0xFF, 0x11, 0x22, 0x33, 0x44});
  expectBody(out, 0x72, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m3 = {
      0x40, 0x00, 0x30, 0x11, 0x48, 0x00, 0x30, 0x22,
      0x40, 0x00, 0x31, 0x33, 0x48, 0x00, 0x31, 0x44,
      0x4C, 0x00, 0x30, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m3);
  CHECK_EQ(s.STKP_address, (uint32_t)0x32);
  CHECK_EQ(countDelayMs(), 1);
  CHECK(findDelayMs(6) > lastSpiEventIndex());

  // Word mode + timed delay (mode 0x02): no commit, delay once after the
  // data loop, address advances size/2 (2 words).
  s = preparedIsp();
  loadAddr(s, 0x00000040u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x73,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x04, 0x02, 3, 0x40, 0x4C, 0x20,
       0xFF, 0xFF, 0x11, 0x22, 0x33, 0x44});
  expectBody(out, 0x73, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m4 = {
      0x40, 0x00, 0x40, 0x11, 0x48, 0x00, 0x40, 0x22,
      0x40, 0x00, 0x41, 0x33, 0x48, 0x00, 0x41, 0x44};
  CHECK_BYTES_EQ(spiMosi(), m4);
  CHECK_EQ(s.STKP_address, (uint32_t)0x42);  // size/2 words in both modes
  CHECK_EQ(countDelayMs(), 1);
  CHECK(findDelayMs(3) > lastSpiEventIndex());

  // Word mode without termination (mode 0x00): no commit/delay/poll.
  s = preparedIsp();
  loadAddr(s, 0x00000050u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x74,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x04, 0x00, 5, 0x40, 0x4C, 0x20,
       0xFF, 0xFF, 0x11, 0x22, 0x33, 0x44});
  expectBody(out, 0x74, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  CHECK_EQ(countSpiTransfers(), 16);
  CHECK_EQ(s.STKP_address, (uint32_t)0x52);
  CHECK_EQ(countDelayMs(), 0);

  // Word mode RDY/BSY poll ready on first poll: 0xF0 returns nonzero.
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x01);
  loadAddr(s, 0x00000060u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x75,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0x08, 5, 0x40, 0x4C, 0x20,
       0xFF, 0xFF, 0xAA, 0xBB});
  expectBody(out, 0x75, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m5 = {
      0x40, 0x00, 0x60, 0xAA, 0x48, 0x00, 0x60, 0xBB,
      0xF0, 0x00, 0x00, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m5);
  CHECK_EQ(s.STKP_address, (uint32_t)0x61);
  CHECK_EQ(countDelayUs(10), 0);

  // Page write + RDY/BSY poll (mode 0xC1 -> commit, mode>>3=0x18 -> bit3).
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x01);
  loadAddr(s, 0x00000070u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x76,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0xC1, 5, 0x40, 0x4C, 0x20,
       0xFF, 0xFF, 0xAA, 0xBB});
  expectBody(out, 0x76, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m6 = {
      0x40, 0x00, 0x70, 0xAA, 0x48, 0x00, 0x70, 0xBB,
      0x4C, 0x00, 0x70, 0x00, 0xF0, 0x00, 0x00, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m6);
  CHECK_EQ(s.STKP_address, (uint32_t)0x71);

  // Word mode RDY/BSY timeout: STKP_timeout=1 ms -> 1000 us, RDY_BSY_TOUT.
  s = preparedIsp(1);
  hosthal::setSpiFixedResponse(0x00);
  loadAddr(s, 0x00000080u);
  hosthal::clearEvents();
  uint64_t t0 = hosthal::nowUs();
  out = testutil::send(
      s, 0x77,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0x08, 5, 0x40, 0x4C, 0x20,
       0xFF, 0xFF, 0xAA, 0xBB});
  uint64_t elapsed = hosthal::nowUs() - t0;
  expectSimpleResponse(out, 0x77, CMD_PROGRAM_FLASH_ISP, STATUS_RDY_BSY_TOUT);
  CHECK_EQ((int)s.STKError, CMD_PROGRAM_FLASH_ISP);
  expectTimeoutWindow(elapsed, 1);
  CHECK_EQ(countTxWithCommand(0xF0), (int)(elapsed / 10) + 1);
  CHECK_EQ(countSpiTransfers(), (2 + (int)(elapsed / 10) + 1) * 4);
  CHECK_EQ(s.STKP_address, (uint32_t)0x81);
}

TEST_CASE(isp_program_flash_value_poll) {
  // Word mode value poll (mode 0x04): busy once, then ready.
  Session s = preparedIsp();
  hosthal::setSpiFixedResponse(0x77);  // ready value
  hosthal::queueSpiResponse(std::vector<uint8_t>{
      0, 0, 0, 0, 0, 0, 0, 0,   // data tx (2 transactions)
      0, 0, 0, 0x55});          // poll1 response == pollVal1 (busy)
  loadAddr(s, 0x00000010u);
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(
      s, 0x80,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0x04, 7, 0x40, 0x4C, 0x20,
       0x55, 0x66, 0xAA, 0xBB});
  expectBody(out, 0x80, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m1 = {
      0x40, 0x00, 0x10, 0xAA, 0x48, 0x00, 0x10, 0xBB,
      0x20, 0x00, 0x10, 0x00, 0x20, 0x00, 0x10, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m1);
  CHECK_EQ(countDelayUs(10), 1);
  CHECK_EQ(s.STKP_address, (uint32_t)0x11);

  // pollVal1 == first data byte: ScratchMonkey delays cmdDelay ms instead
  // of polling (no cmd3 transaction).
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x00);
  loadAddr(s, 0x00000010u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x81,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0x04, 7, 0x40, 0x4C, 0x20,
       0xAA, 0x66, 0xAA, 0xBB});
  expectBody(out, 0x81, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m2 = {
      0x40, 0x00, 0x10, 0xAA, 0x48, 0x00, 0x10, 0xBB};
  CHECK_BYTES_EQ(spiMosi(), m2);
  CHECK_EQ(countDelayMs(), 1);
  CHECK(findDelayMs(7) > lastSpiEventIndex());
  CHECK_EQ(countDelayUs(10), 0);

  // Page write + value poll (mode 0xA1 -> commit, mode>>3=0x14 -> bit2):
  // commit at start address then poll cmd3 at start address until ready.
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x77);  // ready (pollVal1 is 0x55)
  loadAddr(s, 0x00000020u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x83,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0xA1, 0, 0x40, 0x4C, 0x20,
       0x55, 0x66, 0xAA, 0xBB});
  expectBody(out, 0x83, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m3 = {
      0x40, 0x00, 0x20, 0xAA, 0x48, 0x00, 0x20, 0xBB,
      0x4C, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m3);
  CHECK_EQ(s.STKP_address, (uint32_t)0x21);

  // Value poll timeout: STKP_timeout=2 ms, fixed response == pollVal1.
  s = preparedIsp(2);
  hosthal::setSpiFixedResponse(0x55);
  loadAddr(s, 0x00000020u);
  hosthal::clearEvents();
  uint64_t t0 = hosthal::nowUs();
  out = testutil::send(
      s, 0x82,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0x04, 0, 0x40, 0x4C, 0x20,
       0x55, 0x66, 0xAA, 0xBB});
  uint64_t elapsed = hosthal::nowUs() - t0;
  expectSimpleResponse(out, 0x82, CMD_PROGRAM_FLASH_ISP, STATUS_RDY_BSY_TOUT);
  CHECK_EQ((int)s.STKError, CMD_PROGRAM_FLASH_ISP);
  expectTimeoutWindow(elapsed, 2);
  CHECK_EQ(countTxWithCommand(0x20), (int)(elapsed / 10) + 1);
  CHECK_EQ(countSpiTransfers(), (2 + (int)(elapsed / 10) + 1) * 4);
  CHECK_EQ(s.STKP_address, (uint32_t)0x21);
}

TEST_CASE(isp_program_eeprom_traces_and_poll_modes) {
  // Page mode commit at start address; byte addresses cross 0x00FF->0x0100.
  Session s = preparedIsp();
  loadAddr(s, 0x000000FFu);
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(
      s, 0x90,
      {CMD_PROGRAM_EEPROM_ISP, 0x00, 0x02, 0x81, 5, 0xC1, 0xC2, 0xA0,
       0xFF, 0xFF, 0x5A, 0xA5});
  expectBody(out, 0x90, {CMD_PROGRAM_EEPROM_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m1 = {
      0xC1, 0x00, 0xFF, 0x5A, 0xC1, 0x01, 0x00, 0xA5,
      0xC2, 0x00, 0xFF, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m1);
  CHECK_EQ(s.STKP_address, (uint32_t)0x101);  // += size bytes
  CHECK_EQ(countDelayMs(), 0);

  // Word mode without termination: one cmd1 transfer per byte, address += N.
  s = preparedIsp();
  loadAddr(s, 0x00000020u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x91,
      {CMD_PROGRAM_EEPROM_ISP, 0x00, 0x02, 0x00, 5, 0xC1, 0xC2, 0xA0,
       0xFF, 0xFF, 0x5A, 0xA5});
  expectBody(out, 0x91, {CMD_PROGRAM_EEPROM_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m2 = {
      0xC1, 0x00, 0x20, 0x5A, 0xC1, 0x00, 0x21, 0xA5};
  CHECK_BYTES_EQ(spiMosi(), m2);
  CHECK_EQ(s.STKP_address, (uint32_t)0x22);
  CHECK_EQ(countDelayMs(), 0);

  // EEPROM value poll uses pollVal2 (body[9]): fixed response == pollVal2
  // must stay busy until timeout (pollVal1 differs).
  s = preparedIsp(1);
  hosthal::setSpiFixedResponse(0x22);
  loadAddr(s, 0x00000030u);
  hosthal::clearEvents();
  uint64_t t0 = hosthal::nowUs();
  out = testutil::send(
      s, 0x92,
      {CMD_PROGRAM_EEPROM_ISP, 0x00, 0x01, 0x04, 0, 0xC1, 0xC2, 0xA0,
       0x11, 0x22, 0x33});
  uint64_t elapsed = hosthal::nowUs() - t0;
  expectSimpleResponse(out, 0x92, CMD_PROGRAM_EEPROM_ISP, STATUS_RDY_BSY_TOUT);
  CHECK_EQ((int)s.STKError, CMD_PROGRAM_EEPROM_ISP);
  expectTimeoutWindow(elapsed, 1);
  CHECK_EQ(countTxWithCommand(0xA0), (int)(elapsed / 10) + 1);
  CHECK_EQ(countSpiTransfers(), (1 + (int)(elapsed / 10) + 1) * 4);
  CHECK_EQ(s.STKP_address, (uint32_t)0x31);

  // EEPROM special case: pollVal2 == first data byte delays cmdDelay (4 ms)
  // without polling.
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x00);
  loadAddr(s, 0x00000030u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x93,
      {CMD_PROGRAM_EEPROM_ISP, 0x00, 0x01, 0x04, 4, 0xC1, 0xC2, 0xA0,
       0x11, 0xAA, 0xAA});
  expectBody(out, 0x93, {CMD_PROGRAM_EEPROM_ISP, STATUS_CMD_OK});
  CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{0xC1, 0x00, 0x30, 0xAA}));
  CHECK_EQ(countDelayMs(), 1);
  CHECK(findDelayMs(4) > lastSpiEventIndex());
  CHECK_EQ(s.STKP_address, (uint32_t)0x31);
}

TEST_CASE(isp_read_memory_bounds_and_order) {
  // Flash read: low/high byte transfers at same address, captured at the
  // 4th transfer of each transaction, address increments per word.
  Session s = preparedIsp();
  loadAddr(s, 0x00000010u);
  hosthal::queueSpiResponse(std::vector<uint8_t>{
      0, 0, 0, 0x11, 0, 0, 0, 0x22});
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0x95, {CMD_READ_FLASH_ISP, 0x00, 0x02, 0x20});
  expectBody(out, 0x95, {CMD_READ_FLASH_ISP, STATUS_CMD_OK, 0x11, 0x22,
                          STATUS_CMD_OK});
  const std::vector<uint8_t> m1 = {0x20, 0x00, 0x10, 0x00,
                                   0x28, 0x00, 0x10, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m1);
  CHECK_EQ(s.STKP_address, (uint32_t)0x11);

  // Max read size 272 accepted -> body 275 bytes.
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x5A);
  hosthal::clearEvents();
  out = testutil::send(s, 0x96, {CMD_READ_FLASH_ISP, 0x01, 0x10, 0x20});
  CHECK(testutil::frameIsValid(out));
  {
    std::vector<uint8_t> body = testutil::frameBody(out);
    CHECK_EQ((size_t)body.size(), (size_t)275);
    CHECK_EQ((int)body[0], (int)CMD_READ_FLASH_ISP);
    CHECK_EQ((int)body[1], (int)STATUS_CMD_OK);
    CHECK_EQ((int)body[2], 0x5A);
    CHECK_EQ((int)body[273], 0x5A);
    CHECK_EQ((int)body[274], (int)STATUS_CMD_OK);
  }
  CHECK_EQ(s.STKP_address, (uint32_t)136);

  // EEPROM read crosses 0x00FF -> 0x0100; one transfer per byte.
  s = preparedIsp();
  loadAddr(s, 0x000000FFu);
  hosthal::queueSpiResponse(std::vector<uint8_t>{
      0, 0, 0, 0x5A, 0, 0, 0, 0xA5});
  hosthal::clearEvents();
  out = testutil::send(s, 0x97, {CMD_READ_EEPROM_ISP, 0x00, 0x02, 0xA0});
  expectBody(out, 0x97, {CMD_READ_EEPROM_ISP, STATUS_CMD_OK, 0x5A, 0xA5,
                          STATUS_CMD_OK});
  const std::vector<uint8_t> m2 = {0xA0, 0x00, 0xFF, 0x00,
                                   0xA0, 0x01, 0x00, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m2);
  CHECK_EQ(s.STKP_address, (uint32_t)0x101);

  // Max EEPROM read 272 accepted.
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x44);
  hosthal::clearEvents();
  out = testutil::send(s, 0x98, {CMD_READ_EEPROM_ISP, 0x01, 0x10, 0xA0});
  CHECK(testutil::frameIsValid(out));
  {
    std::vector<uint8_t> body = testutil::frameBody(out);
    CHECK_EQ((size_t)body.size(), (size_t)275);
    CHECK_EQ((int)body[1], (int)STATUS_CMD_OK);
    CHECK_EQ((int)body[2], 0x44);
    CHECK_EQ((int)body[273], 0x44);
    CHECK_EQ((int)body[274], (int)STATUS_CMD_OK);
  }
  CHECK_EQ(s.STKP_address, (uint32_t)272);
}

TEST_CASE(isp_fuse_lock_signature_osccal_pollindex) {
  // Program fuse / lock: 4 command bytes at body[1..4], body [cmd, OK, OK],
  // 20 ms write delay.
  Session s = preparedIsp();
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0xA0, {CMD_PROGRAM_FUSE_ISP, 0xAC, 0x80, 0x00, 0x00});
  expectBody(out, 0xA0, {CMD_PROGRAM_FUSE_ISP, STATUS_CMD_OK, STATUS_CMD_OK});
  CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{0xAC, 0x80, 0x00, 0x00}));
  CHECK_EQ(countDelayMs(), 1);
  CHECK(findDelayMs(20) >= 0);

  s = preparedIsp();
  hosthal::clearEvents();
  out = testutil::send(s, 0xA1, {CMD_PROGRAM_LOCK_ISP, 0xAC, 0xE0, 0x00, 0x00});
  expectBody(out, 0xA1, {CMD_PROGRAM_LOCK_ISP, STATUS_CMD_OK, STATUS_CMD_OK});
  CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{0xAC, 0xE0, 0x00, 0x00}));
  CHECK_EQ(countDelayMs(), 1);

  // Read fuse/lock/signature/osccal: send body[2..5], response byte at
  // relative index pollIndex-1 (ScratchMonkey SPITransaction).
  const uint8_t cmds[4] = {CMD_READ_FUSE_ISP, CMD_READ_LOCK_ISP,
                           CMD_READ_SIGNATURE_ISP, CMD_READ_OSCCAL_ISP};
  const uint8_t responses[4] = {0x11, 0x22, 0x33, 0x44};
  uint8_t seq = 0xB0;
  for (int c = 0; c < 4; c++) {
    for (uint8_t pollIndex = 1; pollIndex <= 4; pollIndex++) {
      Session t = preparedIsp();
      hosthal::queueSpiResponse(std::vector<uint8_t>{
          responses[0], responses[1], responses[2], responses[3]});
      hosthal::clearEvents();
      std::vector<uint8_t> body = {cmds[c], pollIndex, 0x30, 0x00, 0x01, 0x00};
      out = testutil::send(t, seq, body);
      uint8_t expected = responses[pollIndex - 1];
      expectBody(out, seq, {cmds[c], STATUS_CMD_OK, expected, STATUS_CMD_OK});
      CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{0x30, 0x00, 0x01, 0x00}));
      if (cmds[c] == CMD_READ_SIGNATURE_ISP) {
        CHECK_EQ((int)t.signature[1], (int)expected);
      }
      seq++;
    }
  }

  // Signature index > 2 is returned but not stored.
  s = preparedIsp();
  hosthal::queueSpiResponse(std::vector<uint8_t>{0, 0, 0, 0x55});
  hosthal::clearEvents();
  out = testutil::send(s, 0xC0,
                       {CMD_READ_SIGNATURE_ISP, 4, 0x30, 0x00, 0x03, 0x00});
  expectBody(out, 0xC0,
             {CMD_READ_SIGNATURE_ISP, STATUS_CMD_OK, 0x55, STATUS_CMD_OK});
  CHECK_EQ((int)s.signature[0], 0);
  CHECK_EQ((int)s.signature[1], 0);
  CHECK_EQ((int)s.signature[2], 0);
}

TEST_CASE(isp_spi_multi_bounded_semantics) {
  // rxStart=0: capture each TX transfer response.
  Session s = preparedIsp();
  hosthal::queueSpiResponse(std::vector<uint8_t>{0xA1, 0xA2, 0xA3, 0xA4});
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(
      s, 0xD0, {CMD_SPI_MULTI, 4, 4, 0, 0x11, 0x22, 0x33, 0x44});
  expectBody(out, 0xD0, {CMD_SPI_MULTI, STATUS_CMD_OK, 0xA1, 0xA2, 0xA3,
                         0xA4, STATUS_CMD_OK});
  CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{0x11, 0x22, 0x33, 0x44}));

  // rxStart=2: skip first two responses, capture the next numRX.
  s = preparedIsp();
  hosthal::queueSpiResponse(std::vector<uint8_t>{0x10, 0x20, 0x30, 0x40});
  hosthal::clearEvents();
  out = testutil::send(
      s, 0xD1, {CMD_SPI_MULTI, 4, 2, 2, 0xAA, 0xBB, 0xCC, 0xDD});
  expectBody(out, 0xD1,
             {CMD_SPI_MULTI, STATUS_CMD_OK, 0x30, 0x40, STATUS_CMD_OK});
  CHECK_BYTES_EQ(spiMosi(),
                 (std::vector<uint8_t>{0xAA, 0xBB, 0xCC, 0xDD}));

  // numRX > numTX-rxStart: extra zero clocks until numRX captured.
  s = preparedIsp();
  hosthal::queueSpiResponse(std::vector<uint8_t>{0x10, 0x20, 0x30, 0x40});
  hosthal::clearEvents();
  out = testutil::send(s, 0xD2, {CMD_SPI_MULTI, 2, 3, 1, 0xAA, 0xBB});
  expectBody(out, 0xD2, {CMD_SPI_MULTI, STATUS_CMD_OK, 0x20, 0x30, 0x40,
                          STATUS_CMD_OK});
  CHECK_BYTES_EQ(spiMosi(),
                 (std::vector<uint8_t>{0xAA, 0xBB, 0x00, 0x00}));

  // rxStart == numTX: the TX transfer response is skipped; all captured bytes
  // come from extra zero clocks.
  s = preparedIsp();
  hosthal::queueSpiResponse(std::vector<uint8_t>{0x99, 0x01, 0x02});
  hosthal::clearEvents();
  out = testutil::send(s, 0xD3, {CMD_SPI_MULTI, 1, 2, 1, 0xAA});
  expectBody(out, 0xD3,
             {CMD_SPI_MULTI, STATUS_CMD_OK, 0x01, 0x02, STATUS_CMD_OK});
  CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{0xAA, 0x00, 0x00}));

  // numTX=0: numRX bytes from extra zero clocks.
  s = preparedIsp();
  hosthal::queueSpiResponse(std::vector<uint8_t>{0x01, 0x02});
  hosthal::clearEvents();
  out = testutil::send(s, 0xD4, {CMD_SPI_MULTI, 0, 2, 0});
  expectBody(out, 0xD4,
             {CMD_SPI_MULTI, STATUS_CMD_OK, 0x01, 0x02, STATUS_CMD_OK});
  CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{0x00, 0x00}));

  // numRX=0: TX loop runs, no captures, no extra clocks.
  s = preparedIsp();
  hosthal::clearEvents();
  out = testutil::send(s, 0xD5, {CMD_SPI_MULTI, 2, 0, 0, 0xAA, 0xBB});
  expectBody(out, 0xD5, {CMD_SPI_MULTI, STATUS_CMD_OK, STATUS_CMD_OK});
  CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{0xAA, 0xBB}));
}

TEST_CASE(isp_leave_and_ui_signature_helpers) {
  // LEAVE requires ISP mode (gated), resets target/pins and ends hardware SPI.
  Session s = preparedIsp();
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_ISP);
  int endBefore = hosthal::spiEndCount();
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0xE0, {CMD_LEAVE_PROGMODE_ISP, 0x00, 0x00});
  expectBody(out, 0xE0, {CMD_LEAVE_PROGMODE_ISP, STATUS_CMD_OK});
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ(s.newClear, true);
  CHECK_EQ(hosthal::spiEndCount(), endBefore + 1);
  CHECK_EQ(countSpiTransfers(), 0);

  // Shield UI helpers work with the hardened validation: synthesized ENTER
  // has msgLength=12, signature read commands have msgLength=6 and valid
  // pollIndex (ISP helper uses raw 4-byte transaction; OLD helper uses
  // CMD_READ_SIGNATURE_ISP with pollIndex 4).
  hosthal::reset();
  Session s1;
  sessionInitDefaults(s1);
  hosthal::setSpiFixedResponse(0x53);
  signatureReadISP(s1);
  CHECK_EQ((int)s1.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ((int)s1.STKError, 0);
  CHECK_EQ((int)s1.signature[0], 0x53);
  CHECK_EQ((int)s1.signature[1], 0x53);
  CHECK_EQ((int)s1.signature[2], 0x53);

  hosthal::reset();
  Session s2;
  sessionInitDefaults(s2);
  hosthal::setSpiFixedResponse(0x53);
  signatureReadOLD(s2);
  CHECK_EQ((int)s2.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ((int)s2.STKError, 0);
  CHECK_EQ((int)s2.signature[0], 0x53);
  CHECK_EQ((int)s2.signature[1], 0x53);
  CHECK_EQ((int)s2.signature[2], 0x53);
}

#endif  // ATMEGAPROG_FRONTEND_SHIELD
