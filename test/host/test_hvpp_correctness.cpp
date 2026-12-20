/*
  test_hvpp_correctness.cpp
  HVPP command validation, PP-mode gating, poll semantics, flash/EEPROM
  program sequencing and fuse/lock BS1/BS2 mapping tests (hardened spec).

  Authoritative fuse BS table (ATmega64A datasheet):
    Write Fuse: Low BS2=0,BS1=0 | High BS2=0,BS1=1 | Extended BS2=1,BS1=0
    Read Fuse/Lock: Low(0) BS2=0,BS1=0 | Lock BS2=0,BS1=1 |
                    Extended(2) BS2=1,BS1=0 | High(1) BS2=1,BS1=1
*/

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

using cmdtest::expectSimpleResponse;
using cmdtest::fresh;
using cmdtest::hasHardwareActivity;

namespace {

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

PinRef logicalPin(uint8_t lp) {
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

void driveRdy(bool high) {
  PinRef p = logicalPin(kLpRdy);
  hosthal::driveExternal(p.port, p.mask, high ? p.mask : 0);
}

void driveDataBus(uint8_t value) {
  for (int i = 0; i < 8; i++) {
    PinRef p = logicalPin((uint8_t)(kLpData0 + i));
    hosthal::driveExternal(p.port, p.mask, (value & (1 << i)) ? p.mask : 0);
  }
}

// Logical pin level after applying events[0..eventIndex-1] (events are PortWrite
// snapshots of the whole port, so scanning is sufficient).
bool levelAt(int eventIndex, uint8_t lp) {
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

uint8_t dataBusAt(int eventIndex) {
  uint8_t v = 0;
  for (int i = 0; i < 8; i++) {
    if (levelAt(eventIndex, (uint8_t)(kLpData0 + i))) v |= (uint8_t)(1 << i);
  }
  return v;
}

// First PortWrite event in [from, to) that leaves the logical pin at 'level'.
int findPinWrite(uint8_t lp, bool level, size_t from = 0, size_t to = (size_t)-1) {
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

int findLastPinWrite(uint8_t lp, bool level) {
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

int countPinWrites(uint8_t lp, bool level) {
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

XtalOp decodeXtalOp(int eventIndex) {
  XtalOp op;
  op.xa1 = levelAt(eventIndex, kLpXa1);
  op.xa0 = levelAt(eventIndex, kLpXa0);
  op.bs1 = levelAt(eventIndex, kLpBs1);
  op.bs2 = levelAt(eventIndex, kLpBs2);
  op.data = dataBusAt(eventIndex);
  return op;
}

// XTAL1 rising-edge event indices in [from, to) (XTAL1 is parked low at idle).
std::vector<int> xtalRises(size_t from = 0, size_t to = (size_t)-1) {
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

bool isCommand(const XtalOp& op, uint8_t command) {
  return op.xa1 && !op.xa0 && op.data == command;
}
bool isAddress(const XtalOp& op, uint8_t address, bool high) {
  return !op.xa1 && !op.xa0 && op.bs1 == high && op.data == address;
}
bool isData(const XtalOp& op, uint8_t data, bool high) {
  return !op.xa1 && op.xa0 && op.bs1 == high && op.data == data;
}

// Fresh session in HVPP programming mode (fixture profile, RDY high, events cleared).
Session preparedPp(uint8_t rdyHigh = true) {
  Session s = fresh();
  s.currentMCUpackage = ATMEGAPROG_BARE_FIXTURE_PACKAGE;
  frontendInit();
  hosthal::clearEvents();
  driveRdy(rdyHigh != 0);
  std::vector<uint8_t> out =
      testutil::send(s, 0x10, {CMD_ENTER_PROGMODE_PP, 10, 0, 6, 0, 0, 0, 0});
  expectSimpleResponse(out, 0x10, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  hosthal::clearEvents();
  return s;
}

void expectFailedNoActivity(Session& s, uint8_t seq,
                            const std::vector<uint8_t>& body, uint8_t cmd) {
  hosthal::clearEvents();
  uint32_t addrBefore = s.STKP_address;
  std::vector<uint8_t> out = testutil::send(s, seq, body);
  expectSimpleResponse(out, seq, cmd, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, (int)cmd);
  CHECK(!hasHardwareActivity());
  CHECK_EQ(s.STKP_address, addrBefore);
}

}  // namespace

TEST_CASE(hvpp_enter_validation_and_package_check) {
  Session s = fresh();
  s.currentMCUpackage = ATMEGAPROG_BARE_FIXTURE_PACKAGE;
  frontendInit();
  hosthal::clearEvents();

  // Truncated ENTER_PROGMODE_PP bodies (< 8 bytes) fail before touching pins.
  for (size_t len = 1; len <= 7; len++) {
    std::vector<uint8_t> body(len, 0);
    body[0] = CMD_ENTER_PROGMODE_PP;
    expectFailedNoActivity(s, (uint8_t)(0x20 + len), body, CMD_ENTER_PROGMODE_PP);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  }

  // Valid 8-byte body with no package: existing STATUS_CMD_TOUT behavior.
  hosthal::clearEvents();
  Session s0 = fresh();
  std::vector<uint8_t> out =
      testutil::send(s0, 0x30, {CMD_ENTER_PROGMODE_PP, 10, 0, 6, 0, 0, 0, 0});
  expectSimpleResponse(out, 0x30, CMD_ENTER_PROGMODE_PP, STATUS_CMD_TOUT);
  CHECK_EQ((int)s0.STKError, CMD_ENTER_PROGMODE_PP);
  CHECK(!hasHardwareActivity());
}

TEST_CASE(hvpp_commands_require_hvpp_progmode) {
  const struct {
    uint8_t cmd;
    std::vector<uint8_t> body;
  } cases[] = {
      {CMD_LEAVE_PROGMODE_PP, {CMD_LEAVE_PROGMODE_PP}},
      {CMD_CHIP_ERASE_PP, {CMD_CHIP_ERASE_PP, 0, 5}},
      {CMD_PROGRAM_FLASH_PP, {CMD_PROGRAM_FLASH_PP, 0, 2, 0x81, 5, 0xAA, 0x55}},
      {CMD_READ_FLASH_PP, {CMD_READ_FLASH_PP, 0, 2}},
      {CMD_PROGRAM_EEPROM_PP, {CMD_PROGRAM_EEPROM_PP, 0, 1, 0x81, 5, 0xAA}},
      {CMD_READ_EEPROM_PP, {CMD_READ_EEPROM_PP, 0, 1}},
      {CMD_PROGRAM_FUSE_PP, {CMD_PROGRAM_FUSE_PP, 0, 0xE2, 0, 5}},
      {CMD_READ_FUSE_PP, {CMD_READ_FUSE_PP, 0}},
      {CMD_PROGRAM_LOCK_PP, {CMD_PROGRAM_LOCK_PP, 0, 0xFC, 0, 5}},
      {CMD_READ_LOCK_PP, {CMD_READ_LOCK_PP, 0}},
      {CMD_READ_SIGNATURE_PP, {CMD_READ_SIGNATURE_PP, 0}},
      {CMD_READ_OSCCAL_PP, {CMD_READ_OSCCAL_PP, 0}},
  };
  for (int mode = 0; mode < 2; mode++) {
    Session s = fresh();
    if (mode == 1) s.progMode = STK_PROGMODE_ISP;
    uint8_t seq = 0x40;
    for (const auto& c : cases) {
      expectFailedNoActivity(s, seq++, c.body, c.cmd);
      CHECK_EQ((int)s.progMode, mode == 1 ? (int)STK_PROGMODE_ISP : (int)STK_PROGMODE_NONE);
    }
  }
}

TEST_CASE(hvpp_leave_requires_mode_and_enter_leave_cycle) {
  Session s = fresh();
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(s, 0x50, {CMD_LEAVE_PROGMODE_PP});
  expectSimpleResponse(out, 0x50, CMD_LEAVE_PROGMODE_PP, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_LEAVE_PROGMODE_PP);
  CHECK(!hasHardwareActivity());

  s = preparedPp(true);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_HVPP);
  out = testutil::send(s, 0x51, {CMD_LEAVE_PROGMODE_PP, 0x00});  // len >= 1 accepted
  expectSimpleResponse(out, 0x51, CMD_LEAVE_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ(s.newClear, true);

  // Second leave is rejected (no longer in HVPP mode) with no pin activity.
  expectFailedNoActivity(s, 0x52, {CMD_LEAVE_PROGMODE_PP}, CMD_LEAVE_PROGMODE_PP);
}

TEST_CASE(hvpp_malformed_and_truncated_command_bodies_rejected) {
  Session s = preparedPp(true);

  // CHIP_ERASE_PP needs >= 3 bytes.
  expectFailedNoActivity(s, 0x60, {CMD_CHIP_ERASE_PP}, CMD_CHIP_ERASE_PP);
  expectFailedNoActivity(s, 0x61, {CMD_CHIP_ERASE_PP, 0}, CMD_CHIP_ERASE_PP);

  // PROGRAM_FLASH_PP: >= 5, size even, 5+size <= msgLength, page mode only.
  expectFailedNoActivity(s, 0x62, {CMD_PROGRAM_FLASH_PP, 0, 2, 0x81}, CMD_PROGRAM_FLASH_PP);
  expectFailedNoActivity(s, 0x63, {CMD_PROGRAM_FLASH_PP, 0, 4, 0x81, 5, 1, 2, 3}, CMD_PROGRAM_FLASH_PP);
  expectFailedNoActivity(s, 0x64, {CMD_PROGRAM_FLASH_PP, 0, 3, 0x81, 5, 1, 2, 3}, CMD_PROGRAM_FLASH_PP);
  expectFailedNoActivity(s, 0x65, {CMD_PROGRAM_FLASH_PP, 0, 2, 0x00, 5, 1, 2}, CMD_PROGRAM_FLASH_PP);
  expectFailedNoActivity(s, 0x66, {CMD_PROGRAM_FLASH_PP, 0, 2, 0x80, 5, 1, 2}, CMD_PROGRAM_FLASH_PP);
  expectFailedNoActivity(s, 0x67, {CMD_PROGRAM_FLASH_PP, 0, 2, 0x02, 5, 1, 2}, CMD_PROGRAM_FLASH_PP);

  // READ_FLASH_PP: >= 3, even, <= 272 (size + 3 <= 275 response body).
  expectFailedNoActivity(s, 0x68, {CMD_READ_FLASH_PP, 0}, CMD_READ_FLASH_PP);
  expectFailedNoActivity(s, 0x69, {CMD_READ_FLASH_PP, 0, 1}, CMD_READ_FLASH_PP);
  expectFailedNoActivity(s, 0x6A, {CMD_READ_FLASH_PP, 0x01, 0x11}, CMD_READ_FLASH_PP);  // 273 odd
  expectFailedNoActivity(s, 0x6B, {CMD_READ_FLASH_PP, 0x01, 0x12}, CMD_READ_FLASH_PP);  // 274 > 272

  // PROGRAM_EEPROM_PP: >= 5, 5+size <= msgLength, page-load or commit bit.
  expectFailedNoActivity(s, 0x6C, {CMD_PROGRAM_EEPROM_PP, 0, 1, 0x81}, CMD_PROGRAM_EEPROM_PP);
  expectFailedNoActivity(s, 0x6D, {CMD_PROGRAM_EEPROM_PP, 0, 2, 0x81, 5, 0xAA}, CMD_PROGRAM_EEPROM_PP);
  expectFailedNoActivity(s, 0x6E, {CMD_PROGRAM_EEPROM_PP, 0, 1, 0x00, 5, 0xAA}, CMD_PROGRAM_EEPROM_PP);
  expectFailedNoActivity(s, 0x6F, {CMD_PROGRAM_EEPROM_PP, 0, 1, 0x40, 5, 0xAA}, CMD_PROGRAM_EEPROM_PP);
  expectFailedNoActivity(s, 0x70, {CMD_PROGRAM_EEPROM_PP, 0, 1, 0x02, 5, 0xAA}, CMD_PROGRAM_EEPROM_PP);

  // READ_EEPROM_PP: >= 3, size <= 272.
  expectFailedNoActivity(s, 0x71, {CMD_READ_EEPROM_PP, 0}, CMD_READ_EEPROM_PP);
  expectFailedNoActivity(s, 0x72, {CMD_READ_EEPROM_PP, 0x01, 0x11}, CMD_READ_EEPROM_PP);  // 273

  // PROGRAM_FUSE_PP: >= 5, fuse index 0..2 only.
  expectFailedNoActivity(s, 0x73, {CMD_PROGRAM_FUSE_PP, 0, 0xE2, 0}, CMD_PROGRAM_FUSE_PP);
  expectFailedNoActivity(s, 0x74, {CMD_PROGRAM_FUSE_PP, 3, 0xE2, 0, 5}, CMD_PROGRAM_FUSE_PP);
  expectFailedNoActivity(s, 0x75, {CMD_PROGRAM_FUSE_PP, 0xFF, 0xE2, 0, 5}, CMD_PROGRAM_FUSE_PP);

  // READ_FUSE_PP: >= 2, fuse index 0..2 only.
  expectFailedNoActivity(s, 0x76, {CMD_READ_FUSE_PP}, CMD_READ_FUSE_PP);
  expectFailedNoActivity(s, 0x77, {CMD_READ_FUSE_PP, 3}, CMD_READ_FUSE_PP);
  expectFailedNoActivity(s, 0x78, {CMD_READ_FUSE_PP, 0xFE}, CMD_READ_FUSE_PP);

  // PROGRAM_LOCK_PP: >= 5; READ_LOCK_PP/READ_SIGNATURE_PP/READ_OSCCAL_PP: >= 2.
  expectFailedNoActivity(s, 0x79, {CMD_PROGRAM_LOCK_PP, 0, 0xFC, 0}, CMD_PROGRAM_LOCK_PP);
  expectFailedNoActivity(s, 0x7A, {CMD_READ_LOCK_PP}, CMD_READ_LOCK_PP);
  expectFailedNoActivity(s, 0x7B, {CMD_READ_SIGNATURE_PP}, CMD_READ_SIGNATURE_PP);
  expectFailedNoActivity(s, 0x7C, {CMD_READ_OSCCAL_PP}, CMD_READ_OSCCAL_PP);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_HVPP);
}

TEST_CASE(hvpp_read_size_boundaries_272_accepted) {
  Session s = preparedPp(true);
  // READ_FLASH_PP 272 bytes -> response body 275 bytes.
  std::vector<uint8_t> out = testutil::send(s, 0x80, {CMD_READ_FLASH_PP, 0x01, 0x10});
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((size_t)testutil::frameBody(out).size(), (size_t)275);
  std::vector<uint8_t> body = testutil::frameBody(out);
  CHECK_EQ((int)body[1], (int)STATUS_CMD_OK);
  CHECK_EQ((int)body[274], (int)STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)136);  // 272 bytes = 136 words

  // READ_EEPROM_PP 272 bytes -> response body 275 bytes.
  s = preparedPp(true);
  out = testutil::send(s, 0x81, {CMD_READ_EEPROM_PP, 0x01, 0x10});
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((size_t)testutil::frameBody(out).size(), (size_t)275);
  CHECK_EQ(s.STKP_address, (uint32_t)272);
}

TEST_CASE(hvpp_poll_timeout_semantics) {
  // Chip erase is used as the vehicle: loadCommand adds 2 us, pulse 1 us.
  Session s = preparedPp(true);

  // RDY already high -> immediate OK, no poll delays.
  hosthal::clearEvents();
  uint64_t t0 = hosthal::nowUs();
  std::vector<uint8_t> out = testutil::send(s, 0x90, {CMD_CHIP_ERASE_PP, 0, 5});
  expectSimpleResponse(out, 0x90, CMD_CHIP_ERASE_PP, STATUS_CMD_OK);
  CHECK(!cmdtest::hasEvent(hosthal::EventType::DelayUs, 10));
  CHECK_EQ(hosthal::nowUs() - t0, (uint64_t)3);  // loadCommand 2 us + pulse 1 us

  // pollTimeout == 0 with RDY low -> OK immediately, no polling/delay.
  driveRdy(false);
  hosthal::clearEvents();
  t0 = hosthal::nowUs();
  out = testutil::send(s, 0x91, {CMD_CHIP_ERASE_PP, 0, 0});
  expectSimpleResponse(out, 0x91, CMD_CHIP_ERASE_PP, STATUS_CMD_OK);
  CHECK_EQ((int)s.STKError, 0);
  CHECK(!cmdtest::hasEvent(hosthal::EventType::DelayUs, 10));
  CHECK_EQ(hosthal::nowUs() - t0, (uint64_t)3);
  int wrLow = findPinWrite(kLpWr, false);
  CHECK(wrLow >= 0);
  CHECK(findPinWrite(kLpWr, true, (size_t)(wrLow + 1)) > wrLow);

  // RDY always low, pollTimeout 3 ms -> timeout after exactly 300 x 10 us.
  hosthal::clearEvents();
  t0 = hosthal::nowUs();
  out = testutil::send(s, 0x92, {CMD_CHIP_ERASE_PP, 0, 3});
  expectSimpleResponse(out, 0x92, CMD_CHIP_ERASE_PP, STATUS_RDY_BSY_TOUT);
  CHECK_EQ((int)s.STKError, CMD_CHIP_ERASE_PP);
  int delay10 = 0;
  for (const hosthal::DelayEvent& d : hosthal::delayEvents()) {
    if (!d.is_ms && d.value == 10) delay10++;
  }
  CHECK_EQ(delay10, 300);
  CHECK_EQ(hosthal::nowUs() - t0, (uint64_t)(2 + 1 + 3000));

  // RDY becomes high mid-poll -> OK before the timeout; with virtual time the
  // fake HAL cannot change RDY asynchronously, so verify RDY high with a
  // nonzero timeout returns immediately without polling delays.
  driveRdy(true);
  hosthal::clearEvents();
  out = testutil::send(s, 0x93, {CMD_CHIP_ERASE_PP, 0, 5});
  expectSimpleResponse(out, 0x93, CMD_CHIP_ERASE_PP, STATUS_CMD_OK);
  CHECK(!cmdtest::hasEvent(hosthal::EventType::DelayUs, 10));
}

TEST_CASE(hvpp_chip_erase_pulse_width_and_timeout) {
  Session s = preparedPp(true);
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(s, 0x94, {CMD_CHIP_ERASE_PP, 2, 5});
  expectSimpleResponse(out, 0x94, CMD_CHIP_ERASE_PP, STATUS_CMD_OK);
  int wrLow = findPinWrite(kLpWr, false);
  int wrHigh = findPinWrite(kLpWr, true, wrLow + 1);
  CHECK(wrLow >= 0);
  CHECK(wrHigh > wrLow);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  if (wrLow >= 0 && (size_t)(wrLow + 1) < ev.size()) {
    CHECK(ev[wrLow + 1].type == hosthal::EventType::DelayMs);
    CHECK_EQ((int)ev[wrLow + 1].a, 2);
  }
  // First XTAL op is loadCommand(0x80), then WR pulse.
  std::vector<int> ops = xtalRises();
  CHECK_EQ((size_t)ops.size(), (size_t)1);
  if (!ops.empty()) CHECK(isCommand(decodeXtalOp(ops[0]), 0x80));
}

TEST_CASE(hvpp_program_flash_uses_start_address_and_always_leaves_mode) {
  Session s = preparedPp(true);
  std::vector<uint8_t> out =
      testutil::send(s, 0xA0, {CMD_LOAD_ADDRESS, 0x00, 0x00, 0x01, 0xF0});
  expectSimpleResponse(out, 0xA0, CMD_LOAD_ADDRESS, STATUS_CMD_OK);
  hosthal::clearEvents();

  // 2 words, page mode + commit (0x81, no last-page bit 0x40), poll 5 ms.
  out = testutil::send(s, 0xA1, {CMD_PROGRAM_FLASH_PP, 0x00, 0x04, 0x81, 5,
                                 0x11, 0x22, 0x33, 0x44});
  expectSimpleResponse(out, 0xA1, CMD_PROGRAM_FLASH_PP, STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0x1F2);  // += size/2 (2 words)

  int wrLow = findPinWrite(kLpWr, false);
  int wrHigh = findPinWrite(kLpWr, true, wrLow + 1);
  CHECK(wrLow >= 0);
  CHECK(wrHigh > wrLow);
  // Pulse width 0 -> 1 us delay between WR low and high.
  const std::vector<hosthal::Event>& ev = hosthal::events();
  if (wrLow >= 0 && (size_t)(wrLow + 1) < ev.size()) {
    CHECK(ev[wrLow + 1].type == hosthal::EventType::DelayUs);
    CHECK_EQ((int)ev[wrLow + 1].a, 1);
  }
  // XTAL ops before commit: command 0x10, word0 addr/data lo/hi,
  // word1 addr/data lo/hi, then high-address load using START address >> 8.
  std::vector<int> ops = xtalRises(0, (size_t)wrLow);
  CHECK_EQ((size_t)ops.size(), (size_t)8);
  if (ops.size() == 8) {
    CHECK(isCommand(decodeXtalOp(ops[0]), 0x10));
    CHECK(isAddress(decodeXtalOp(ops[1]), 0xF0, false));
    CHECK(isData(decodeXtalOp(ops[2]), 0x11, false));
    CHECK(isData(decodeXtalOp(ops[3]), 0x22, true));
    CHECK(isAddress(decodeXtalOp(ops[4]), 0xF1, false));
    CHECK(isData(decodeXtalOp(ops[5]), 0x33, false));
    CHECK(isData(decodeXtalOp(ops[6]), 0x44, true));
    // Commit high byte is startAddress>>8 == 0x01, NOT post-increment 0x02.
    CHECK(isAddress(decodeXtalOp(ops[7]), 0x01, true));
    CHECK_EQ((int)decodeXtalOp(ops[7]).data, 0x01);
  }
  // Explicit BS2 low after the page-load phase, before commit.
  int lastPagelHigh = findLastPinWrite(kLpPagel, true);
  int bs2Low = findPinWrite(kLpBs2, false, (size_t)(lastPagelHigh + 1),
                            (size_t)wrLow);
  CHECK(bs2Low > lastPagelHigh);
  CHECK(bs2Low < wrLow);
  // loadCommand(0x00) is sent unconditionally at the end (after WR high),
  // even though mode bit 0x40 was clear.
  std::vector<int> allOps = xtalRises();
  CHECK_EQ(allOps.size(), ops.size() + 1);
  if (!allOps.empty()) {
    XtalOp last = decodeXtalOp(allOps.back());
    CHECK(allOps.back() > wrHigh);
    CHECK(isCommand(last, 0x00));
    CHECK_EQ((int)last.bs1, 0);
    CHECK_EQ((int)last.bs2, 0);
  }
}

TEST_CASE(hvpp_program_flash_last_page_and_timeout_still_leave_mode) {
  Session s = preparedPp(true);
  CHECK(testutil::send(s, 0xB0, {CMD_LOAD_ADDRESS, 0x00, 0x00, 0x02, 0x00}).size() > 0);
  hosthal::clearEvents();
  // mode 0x41: page load + last-page hint, no commit.
  std::vector<uint8_t> out =
      testutil::send(s, 0xB1, {CMD_PROGRAM_FLASH_PP, 0x00, 0x02, 0x41, 5, 0xA1, 0xB2});
  expectSimpleResponse(out, 0xB1, CMD_PROGRAM_FLASH_PP, STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0x201);
  CHECK_EQ(findPinWrite(kLpWr, false), -1);  // no commit pulse
  std::vector<int> ops = xtalRises();
  CHECK_EQ((size_t)ops.size(), (size_t)5);  // cmd 0x10 + addr/lo/hi + cmd 0x00
  if (!ops.empty()) CHECK(isCommand(decodeXtalOp(ops.back()), 0x00));

  // Commit timeout: RDY low, pollTimeout 1 ms -> RDY_BSY_TOUT but still exits
  // flash programming mode with loadCommand(0x00).
  driveRdy(false);
  hosthal::clearEvents();
  uint64_t t0 = hosthal::nowUs();
  out = testutil::send(s, 0xB2, {CMD_PROGRAM_FLASH_PP, 0x00, 0x02, 0x81, 1, 0x5A, 0xA5});
  expectSimpleResponse(out, 0xB2, CMD_PROGRAM_FLASH_PP, STATUS_RDY_BSY_TOUT);
  CHECK_EQ((int)s.STKError, CMD_PROGRAM_FLASH_PP);
  CHECK_EQ(s.STKP_address, (uint32_t)0x202);  // still incremented by 1 word
  int delay10 = 0;
  for (const hosthal::DelayEvent& d : hosthal::delayEvents()) {
    if (!d.is_ms && d.value == 10) delay10++;
  }
  CHECK_EQ(delay10, 100);  // exactly 1 ms
  (void)t0;
  std::vector<int> timeoutOps = xtalRises();
  CHECK(!timeoutOps.empty());
  if (!timeoutOps.empty()) CHECK(isCommand(decodeXtalOp(timeoutOps.back()), 0x00));
}

TEST_CASE(hvpp_program_eeprom_traces_and_mode_tolerance) {
  Session s = preparedPp(true);
  CHECK(testutil::send(s, 0xC0, {CMD_LOAD_ADDRESS, 0x00, 0x00, 0x00, 0x20}).size() > 0);
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0xC1, {CMD_PROGRAM_EEPROM_PP, 0x00, 0x02, 0x81, 5, 0x5A, 0xA5});
  expectSimpleResponse(out, 0xC1, CMD_PROGRAM_EEPROM_PP, STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0x22);  // incremented per byte
  int wrLow = findPinWrite(kLpWr, false);
  CHECK(wrLow >= 0);
  int wrHigh = findPinWrite(kLpWr, true, wrLow + 1);
  CHECK(wrHigh > wrLow);
  std::vector<int> ops = xtalRises(0, (size_t)wrLow);
  // cmd 0x11, high addr, (low addr, data) x2
  CHECK_EQ((size_t)ops.size(), (size_t)6);
  if (ops.size() == 6) {
    CHECK(isCommand(decodeXtalOp(ops[0]), 0x11));
    CHECK(isAddress(decodeXtalOp(ops[1]), 0x00, true));
    CHECK(isAddress(decodeXtalOp(ops[2]), 0x20, false));
    CHECK(isData(decodeXtalOp(ops[3]), 0x5A, false));
    CHECK(isAddress(decodeXtalOp(ops[4]), 0x21, false));
    CHECK(isData(decodeXtalOp(ops[5]), 0xA5, false));
  }
  CHECK_EQ(countPinWrites(kLpPagel, true), 2);
  // Explicit BS2 low and BS1 low after page load, before commit WR pulse.
  int lastPagelHigh = findLastPinWrite(kLpPagel, true);
  int bs2Low = findPinWrite(kLpBs2, false, (size_t)(lastPagelHigh + 1),
                            (size_t)wrLow);
  int bs1Low = findPinWrite(kLpBs1, false, (size_t)(lastPagelHigh + 1),
                            (size_t)wrLow);
  CHECK(bs2Low > lastPagelHigh && bs2Low < wrLow);
  CHECK(bs1Low > lastPagelHigh && bs1Low < wrLow);
  // Always loadCommand(0x00) after operation (mode bit 0x40 not set).
  std::vector<int> allOps = xtalRises();
  CHECK_EQ(allOps.size(), ops.size() + 1);
  if (!allOps.empty()) {
    CHECK(allOps.back() > wrHigh);
    CHECK(isCommand(decodeXtalOp(allOps.back()), 0x00));
  }

  // Host sends 0xC0 (commit bit set, page-load bit clear): tolerated.
  s = preparedPp(true);
  CHECK(testutil::send(s, 0xC2, {CMD_LOAD_ADDRESS, 0x00, 0x00, 0x00, 0x40}).size() > 0);
  hosthal::clearEvents();
  out = testutil::send(s, 0xC3, {CMD_PROGRAM_EEPROM_PP, 0x00, 0x02, 0xC0, 5, 0x11, 0x22});
  expectSimpleResponse(out, 0xC3, CMD_PROGRAM_EEPROM_PP, STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0x42);
  CHECK_EQ(countPinWrites(kLpPagel, true), 2);
  CHECK(findPinWrite(kLpWr, false) >= 0);
  std::vector<int> opsC0 = xtalRises();
  CHECK(!opsC0.empty());
  if (!opsC0.empty()) CHECK(isCommand(decodeXtalOp(opsC0.back()), 0x00));

  // Load-only mode 0x01: no WR pulse, but still exits programming mode.
  s = preparedPp(true);
  hosthal::clearEvents();
  out = testutil::send(s, 0xC4, {CMD_PROGRAM_EEPROM_PP, 0x00, 0x01, 0x01, 5, 0x77});
  expectSimpleResponse(out, 0xC4, CMD_PROGRAM_EEPROM_PP, STATUS_CMD_OK);
  CHECK_EQ(findPinWrite(kLpWr, false), -1);
  std::vector<int> opsLoadOnly = xtalRises();
  CHECK(!opsLoadOnly.empty());
  if (!opsLoadOnly.empty()) CHECK(isCommand(decodeXtalOp(opsLoadOnly.back()), 0x00));

  // Commit timeout: RDY low, poll 1 ms -> RDY_BSY_TOUT, still leaves mode.
  s = preparedPp(true);
  driveRdy(false);
  hosthal::clearEvents();
  out = testutil::send(s, 0xD0, {CMD_PROGRAM_EEPROM_PP, 0x00, 0x01, 0x80, 1, 0x99});
  expectSimpleResponse(out, 0xD0, CMD_PROGRAM_EEPROM_PP, STATUS_RDY_BSY_TOUT);
  CHECK_EQ((int)s.STKError, CMD_PROGRAM_EEPROM_PP);
  CHECK_EQ(s.STKP_address, (uint32_t)0x01);
  int delay10 = 0;
  for (const hosthal::DelayEvent& d : hosthal::delayEvents()) {
    if (!d.is_ms && d.value == 10) delay10++;
  }
  CHECK_EQ(delay10, 100);
  std::vector<int> opsTimeout = xtalRises();
  CHECK(!opsTimeout.empty());
  if (!opsTimeout.empty()) CHECK(isCommand(decodeXtalOp(opsTimeout.back()), 0x00));
}

TEST_CASE(hvpp_fuse_program_bs_table_and_restore) {
  // Write fuse: index 0 Low BS2=0,BS1=0; 1 High BS2=0,BS1=1; 2 Ext BS2=1,BS1=0.
  const bool expBs2[3] = {false, false, true};
  const bool expBs1[3] = {false, true, false};
  for (uint8_t fuse = 0; fuse < 3; fuse++) {
    Session s = preparedPp(true);
    hosthal::clearEvents();
    std::vector<uint8_t> out =
        testutil::send(s, 0xE0 + fuse, {CMD_PROGRAM_FUSE_PP, fuse, 0xA5, 0, 5});
    expectSimpleResponse(out, 0xE0 + fuse, CMD_PROGRAM_FUSE_PP, STATUS_CMD_OK);

    int wrLow = findPinWrite(kLpWr, false);
    int wrHigh = findPinWrite(kLpWr, true, wrLow + 1);
    CHECK(wrLow >= 0);
    CHECK(wrHigh > wrLow);
    CHECK_EQ((int)levelAt(wrLow, kLpBs1), (int)expBs1[fuse]);
    CHECK_EQ((int)levelAt(wrLow, kLpBs2), (int)expBs2[fuse]);
    // Datasheet: after high/ext fuse write restore BS1=0 and BS2=0.
    int restoreBs1 = findPinWrite(kLpBs1, false, (size_t)(wrHigh + 1));
    int restoreBs2 = findPinWrite(kLpBs2, false, (size_t)(wrHigh + 1));
    CHECK(restoreBs1 > wrHigh);
    CHECK(restoreBs2 > wrHigh);
    CHECK_EQ((int)levelAt((int)hosthal::events().size(), kLpBs1), 0);
    CHECK_EQ((int)levelAt((int)hosthal::events().size(), kLpBs2), 0);
    // Fuse data byte loaded and command 0x40 issued.
    std::vector<int> ops = xtalRises(0, (size_t)wrLow);
    CHECK_EQ((size_t)ops.size(), (size_t)2);
    if (ops.size() == 2) {
      CHECK(isCommand(decodeXtalOp(ops[0]), 0x40));
      CHECK(isData(decodeXtalOp(ops[1]), 0xA5, false));
    }
  }

  // Nonzero pulse width -> DelayMs(pulse) between WR low/high.
  Session s = preparedPp(true);
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0xE4, {CMD_PROGRAM_FUSE_PP, 0, 0xE2, 4, 5});
  expectSimpleResponse(out, 0xE4, CMD_PROGRAM_FUSE_PP, STATUS_CMD_OK);
  int wrLow = findPinWrite(kLpWr, false);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  CHECK(wrLow >= 0);
  if (wrLow >= 0 && (size_t)(wrLow + 1) < ev.size()) {
    CHECK(ev[wrLow + 1].type == hosthal::EventType::DelayMs);
    CHECK_EQ((int)ev[wrLow + 1].a, 4);
  }
}

TEST_CASE(hvpp_fuse_read_bs_table_and_oe_settle) {
  // Read fuse: index 0 Low BS2=0,BS1=0; 1 High BS2=1,BS1=1; 2 Ext BS2=1,BS1=0.
  const bool expBs2[3] = {false, true, true};
  const bool expBs1[3] = {false, true, false};
  const uint8_t values[3] = {0x5A, 0xA5, 0x3C};
  for (uint8_t fuse = 0; fuse < 3; fuse++) {
    Session s = preparedPp(true);
    driveDataBus(values[fuse]);
    hosthal::clearEvents();
    std::vector<uint8_t> out = testutil::send(s, 0xF0 + fuse, {CMD_READ_FUSE_PP, fuse});
    CHECK(testutil::frameIsValid(out));
    CHECK_EQ((int)testutil::frameSeq(out), (int)(0xF0 + fuse));
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{CMD_READ_FUSE_PP, STATUS_CMD_OK, values[fuse]}));
    int oeLow = findPinWrite(kLpOe, false);
    int oeHigh = findPinWrite(kLpOe, true, oeLow + 1);
    CHECK(oeLow >= 0);
    CHECK(oeHigh > oeLow);
    CHECK_EQ((int)levelAt(oeLow, kLpBs1), (int)expBs1[fuse]);
    CHECK_EQ((int)levelAt(oeLow, kLpBs2), (int)expBs2[fuse]);
    // OE settle delay (1 us) between OE low and data sample/OE high.
    bool settle = false;
    const std::vector<hosthal::Event>& ev = hosthal::events();
    for (int i = oeLow + 1; i < oeHigh; i++) {
      if (ev[i].type == hosthal::EventType::DelayUs && ev[i].a == 1) settle = true;
    }
    CHECK(settle);
  }
}

TEST_CASE(hvpp_lock_program_and_read_bs_levels) {
  Session s = preparedPp(true);
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0x60, {CMD_PROGRAM_LOCK_PP, 0, 0xFC, 0, 5});
  expectSimpleResponse(out, 0x60, CMD_PROGRAM_LOCK_PP, STATUS_CMD_OK);
  int wrLow = findPinWrite(kLpWr, false);
  int wrHigh = findPinWrite(kLpWr, true, wrLow + 1);
  CHECK(wrLow >= 0);
  CHECK(wrHigh > wrLow);
  // Lock write: explicit BS1=0, BS2=0 before WR commit.
  CHECK_EQ((int)levelAt(wrLow, kLpBs1), 0);
  CHECK_EQ((int)levelAt(wrLow, kLpBs2), 0);
  int lastXtalBefore = -1;
  for (int idx : xtalRises(0, (size_t)wrLow)) lastXtalBefore = idx;
  CHECK(lastXtalBefore >= 0);
  // Load command 0x20 then data 0xFC.
  std::vector<int> ops = xtalRises(0, (size_t)wrLow);
  CHECK_EQ((size_t)ops.size(), (size_t)2);
  if (ops.size() == 2) {
    CHECK(isCommand(decodeXtalOp(ops[0]), 0x20));
    CHECK(isData(decodeXtalOp(ops[1]), 0xFC, false));
  }
  int bs1Low = findPinWrite(kLpBs1, false, (size_t)(lastXtalBefore + 1), (size_t)wrLow);
  int bs2Low = findPinWrite(kLpBs2, false, (size_t)(lastXtalBefore + 1), (size_t)wrLow);
  CHECK(bs1Low > lastXtalBefore && bs1Low < wrLow);
  CHECK(bs2Low > lastXtalBefore && bs2Low < wrLow);

  // Lock read: BS2=0, BS1=1 at OE low.
  s = preparedPp(true);
  driveDataBus(0x3F);
  hosthal::clearEvents();
  out = testutil::send(s, 0x61, {CMD_READ_LOCK_PP, 0});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_LOCK_PP, STATUS_CMD_OK, 0x3F}));
  int oeLow = findPinWrite(kLpOe, false);
  CHECK(oeLow >= 0);
  CHECK_EQ((int)levelAt(oeLow, kLpBs2), 0);
  CHECK_EQ((int)levelAt(oeLow, kLpBs1), 1);

  // Lock program pulse width -> DelayMs(3).
  s = preparedPp(true);
  hosthal::clearEvents();
  out = testutil::send(s, 0x62, {CMD_PROGRAM_LOCK_PP, 0, 0xFE, 3, 5});
  expectSimpleResponse(out, 0x62, CMD_PROGRAM_LOCK_PP, STATUS_CMD_OK);
  wrLow = findPinWrite(kLpWr, false);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  CHECK(wrLow >= 0);
  if (wrLow >= 0 && (size_t)(wrLow + 1) < ev.size()) {
    CHECK(ev[wrLow + 1].type == hosthal::EventType::DelayMs);
    CHECK_EQ((int)ev[wrLow + 1].a, 3);
  }
}

TEST_CASE(hvpp_signature_and_osccal_reads_and_index_handling) {
  Session s = preparedPp(true);
  const uint8_t sig[3] = {0x1E, 0x96, 0x02};
  for (uint8_t idx = 0; idx < 3; idx++) {
    hosthal::clearEvents();
    driveDataBus(sig[idx]);
    std::vector<uint8_t> out = testutil::send(s, (uint8_t)(0x110 + idx), {CMD_READ_SIGNATURE_PP, idx});
    CHECK(testutil::frameIsValid(out));
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{CMD_READ_SIGNATURE_PP, STATUS_CMD_OK, sig[idx]}));
    CHECK_EQ((int)s.signature[idx], (int)sig[idx]);
    int oeLow = findPinWrite(kLpOe, false);
    CHECK(oeLow >= 0);
    CHECK_EQ((int)levelAt(oeLow, kLpBs1), 0);  // signature read uses BS1=0
  }
  // Index > 2 is read and returned but not stored.
  hosthal::clearEvents();
  driveDataBus(0x77);
  std::vector<uint8_t> out = testutil::send(s, 0x70, {CMD_READ_SIGNATURE_PP, 3});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_SIGNATURE_PP, STATUS_CMD_OK, 0x77}));
  CHECK_EQ((int)s.signature[0], 0x1E);
  CHECK_EQ((int)s.signature[1], 0x96);
  CHECK_EQ((int)s.signature[2], 0x02);

  hosthal::clearEvents();
  driveDataBus(0x42);
  out = testutil::send(s, 0x71, {CMD_READ_OSCCAL_PP, 0x00});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_OSCCAL_PP, STATUS_CMD_OK, 0x42}));
  int oeLow = findPinWrite(kLpOe, false);
  CHECK(oeLow >= 0);
  CHECK_EQ((int)levelAt(oeLow, kLpBs1), 1);  // OSCCAL read uses BS1=1
}
