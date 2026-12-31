/*
  test_hvpp_correctness.cpp
  HVPP command validation, PP-mode gating and poll-semantics tests
  (hardened spec). Bus-cycle sequencing and fuse/lock BS tables are in
  test_hvpp_program_sequences.cpp.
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
#include "hvpp_test_utils.h"

using namespace hvpptest;
using cmdtest::expectSimpleResponse;
using cmdtest::fresh;
using cmdtest::hasHardwareActivity;

TEST_CASE(hvpp_enter_validation_and_package_check) {
  Session s = fresh();
  s.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::clearEvents();

  // Truncated ENTER_PROGMODE_PP bodies (< 8 bytes) fail before touching pins.
  for (size_t len = 1; len <= 7; len++) {
    std::vector<uint8_t> body(len, 0);
    body[0] = CMD_ENTER_PROGMODE_PP;
    expectFailedNoActivity(s, (uint8_t)(0x20 + len), body, CMD_ENTER_PROGMODE_PP);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  }

  // Valid 8-byte body with no package: shield fails before any pin activity
  // with STATUS_CMD_FAILED (only OK / FAILED are valid ENTER_PP statuses per
  // AVR068 5.3.1 / AVR079 5.1); bare uses the target-independent fixed-signal
  // HVPP fixture and attempts entry, but RDY stays low -> failed entry returns
  // STATUS_CMD_FAILED, leaves no active HVPP session, and releases target
  // power/bus safely.
  hosthal::clearEvents();
  Session s0 = fresh();
  std::vector<uint8_t> out =
      testutil::send(s0, 0x30, {CMD_ENTER_PROGMODE_PP, 10, 0, 6, 0, 0, 0, 0});
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  expectSimpleResponse(out, 0x30, CMD_ENTER_PROGMODE_PP, STATUS_CMD_FAILED);
  CHECK_EQ((int)s0.STKError, CMD_ENTER_PROGMODE_PP);
  CHECK(!hasHardwareActivity());
  CHECK_EQ((int)s0.progMode, (int)STK_PROGMODE_NONE);
#else
  expectSimpleResponse(out, 0x30, CMD_ENTER_PROGMODE_PP, STATUS_CMD_FAILED);
  CHECK_EQ((int)s0.STKError, CMD_ENTER_PROGMODE_PP);
  CHECK_EQ((int)s0.currentMCUpackage, (int)ATMEGAPROG_BARE_HVPP_PROFILE);
  CHECK_EQ((int)s0.currentMCU.size, 40);    // generic fixture profile loaded
  CHECK_EQ((int)s0.HVPP.PAGEL, 9);
  CHECK_EQ((int)s0.progMode, (int)STK_PROGMODE_NONE);
  CHECK(hasHardwareActivity());
  // Failed-entry cleanup: 12 V off, reset held low, bus/control pins released.
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), 0x02);  // D39=0, D40=1
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTA), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTC), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTC), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTD), 0);
  // A later PP data command is rejected as not in HVPP mode with no activity.
  expectFailedNoActivity(s0, 0x31, {CMD_READ_SIGNATURE_PP, 0},
                         CMD_READ_SIGNATURE_PP);
  CHECK_EQ((int)s0.progMode, (int)STK_PROGMODE_NONE);
#endif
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

  // PROGRAM_FLASH_PP: >= 5, size even, 5+size <= msgLength (both word/byte
  // mode bit0=0 and page mode bit0=1 are valid AVR068 modes).
  expectFailedNoActivity(s, 0x62, {CMD_PROGRAM_FLASH_PP, 0, 2, 0x81}, CMD_PROGRAM_FLASH_PP);
  expectFailedNoActivity(s, 0x63, {CMD_PROGRAM_FLASH_PP, 0, 4, 0x81, 5, 1, 2, 3}, CMD_PROGRAM_FLASH_PP);
  expectFailedNoActivity(s, 0x64, {CMD_PROGRAM_FLASH_PP, 0, 3, 0x81, 5, 1, 2, 3}, CMD_PROGRAM_FLASH_PP);
  expectFailedNoActivity(s, 0x65, {CMD_PROGRAM_FLASH_PP, 0, 4, 0xC0, 5, 1, 2}, CMD_PROGRAM_FLASH_PP);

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

  // PROGRAM_FUSE_PP: >= 5, fuse index 0..3 (low/high/ext/ext2) only.
  expectFailedNoActivity(s, 0x73, {CMD_PROGRAM_FUSE_PP, 0, 0xE2, 0}, CMD_PROGRAM_FUSE_PP);
  expectFailedNoActivity(s, 0x74, {CMD_PROGRAM_FUSE_PP, 4, 0xE2, 0, 5}, CMD_PROGRAM_FUSE_PP);
  expectFailedNoActivity(s, 0x75, {CMD_PROGRAM_FUSE_PP, 0xFF, 0xE2, 0, 5}, CMD_PROGRAM_FUSE_PP);

  // READ_FUSE_PP: >= 2, fuse index 0..3 only.
  expectFailedNoActivity(s, 0x76, {CMD_READ_FUSE_PP}, CMD_READ_FUSE_PP);
  expectFailedNoActivity(s, 0x77, {CMD_READ_FUSE_PP, 4}, CMD_READ_FUSE_PP);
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
  // Chip erase is used as the vehicle. With the default control stack:
  // loadCommand = apply settle 1 + XTAL setup/high/low 3 = 4 us,
  // commitWrite = done apply 1 + commit assert settle 1 + 1 us pulse +
  // done release settle 1 = 4 us -> 8 us total.
  Session s = preparedPp(true);

  // RDY already high -> immediate OK, no poll delays.
  hosthal::clearEvents();
  uint64_t t0 = hosthal::nowUs();
  std::vector<uint8_t> out = testutil::send(s, 0x90, {CMD_CHIP_ERASE_PP, 0, 5});
  expectSimpleResponse(out, 0x90, CMD_CHIP_ERASE_PP, STATUS_CMD_OK);
  CHECK(!cmdtest::hasEvent(hosthal::EventType::DelayUs, 10));
  CHECK_EQ(hosthal::nowUs() - t0, (uint64_t)8);  // loadCommand 4 us + commitWrite 4 us

  // pollTimeout == 0 with RDY low -> OK immediately, no polling/delay.
  driveRdy(false);
  hosthal::clearEvents();
  t0 = hosthal::nowUs();
  out = testutil::send(s, 0x91, {CMD_CHIP_ERASE_PP, 0, 0});
  expectSimpleResponse(out, 0x91, CMD_CHIP_ERASE_PP, STATUS_CMD_OK);
  CHECK_EQ((int)s.STKError, 0);
  CHECK(!cmdtest::hasEvent(hosthal::EventType::DelayUs, 10));
  CHECK_EQ(hosthal::nowUs() - t0, (uint64_t)8);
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
  CHECK_EQ(hosthal::nowUs() - t0, (uint64_t)(8 + 3000));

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
  bool sawPulseMs = false;
  for (size_t i = (size_t)wrLow + 1; i < (size_t)wrHigh && i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayMs && ev[i].a == 2) sawPulseMs = true;
  }
  CHECK(sawPulseMs);
  // First XTAL op is loadCommand(0x80), then WR pulse.
  std::vector<int> ops = xtalRises();
  CHECK_EQ((size_t)ops.size(), (size_t)1);
  if (!ops.empty()) CHECK(isCommand(decodeXtalOp(ops[0]), 0x80));
}
