/*
  test_hvsp_validation.cpp
  HVSP compile-out/rejection on bare, HVSP session gating, ENTER validation,
  and malformed/truncated/out-of-range body validation for every HVSP handler
  (failed requests must not touch pins or change STKP_address).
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
#include "hvsp_test_utils.h"

using namespace hvsptest;
using cmdtest::fresh;
using cmdtest::hasHardwareActivity;

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560

TEST_CASE(hvsp_bare_rejects_all_hvsp_commands_without_activity) {
  Session s = fresh();
  const std::vector<std::vector<uint8_t> > cases = {
      enterBodyDefault(),
      {CMD_LEAVE_PROGMODE_HVSP},
      {CMD_CHIP_ERASE_HVSP, 0, 0},
      {CMD_PROGRAM_FLASH_HVSP, 0, 2, 0x81, 0, 0xAA, 0x55},
      {CMD_READ_FLASH_HVSP, 0, 2},
      {CMD_PROGRAM_EEPROM_HVSP, 0, 1, 0x81, 0, 0xAA},
      {CMD_READ_EEPROM_HVSP, 0, 1},
      {CMD_PROGRAM_FUSE_HVSP, 0, 0xE2, 0},
      {CMD_READ_FUSE_HVSP, 0},
      {CMD_PROGRAM_LOCK_HVSP, 0, 0xFC, 0},
      {CMD_READ_LOCK_HVSP},
      {CMD_READ_SIGNATURE_HVSP, 0},
      {CMD_READ_OSCCAL_HVSP},
      enterBody(0, 0, 0, 0, 0, 0, 0, 0, CMD_ENTER_PROGMODE_HVSP_STK600),
      {CMD_LEAVE_PROGMODE_HVSP_STK600},
  };
  uint8_t seq = 0x30;
  for (size_t i = 0; i < cases.size(); i++) {
    hosthal::clearEvents();
    std::vector<uint8_t> out = testutil::send(s, seq, cases[i]);
    const uint8_t cmd = cases[i][0];
    cmdtest::expectSimpleResponse(out, seq, cmd, STATUS_CMD_FAILED);
    CHECK_EQ((int)s.STKError, (int)cmd);
    CHECK(!hasHardwareActivity());
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
    seq++;
  }
}

#endif  // BARE

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

TEST_CASE(hvsp_commands_require_hvsp_progmode) {
  const std::vector<std::vector<uint8_t> > cases = {
      {CMD_LEAVE_PROGMODE_HVSP},
      {CMD_LEAVE_PROGMODE_HVSP_STK600},
      {CMD_CHIP_ERASE_HVSP, 0, 0},
      {CMD_PROGRAM_FLASH_HVSP, 0, 2, 0x81, 0, 0xAA, 0x55},
      {CMD_READ_FLASH_HVSP, 0, 2},
      {CMD_PROGRAM_EEPROM_HVSP, 0, 1, 0x81, 0, 0xAA},
      {CMD_READ_EEPROM_HVSP, 0, 1},
      {CMD_PROGRAM_FUSE_HVSP, 0, 0xE2, 0},
      {CMD_READ_FUSE_HVSP, 0},
      {CMD_PROGRAM_LOCK_HVSP, 0, 0xFC, 0},
      {CMD_READ_LOCK_HVSP},
      {CMD_READ_SIGNATURE_HVSP, 0},
      {CMD_READ_OSCCAL_HVSP},
  };
  for (int mode = 0; mode < 2; mode++) {
    Session s = fresh();
    s.currentMCUpackage = kHvspPackage;
    if (mode == 1) s.progMode = STK_PROGMODE_ISP;
    uint8_t seq = 0x40;
    for (size_t i = 0; i < cases.size(); i++) {
      expectFailedNoActivity(s, seq++, cases[i]);
      CHECK_EQ((int)s.progMode,
               mode == 1 ? (int)STK_PROGMODE_ISP : (int)STK_PROGMODE_NONE);
    }
  }
}

TEST_CASE(hvsp_enter_validation_and_no_package) {
  const uint8_t cmds[] = {CMD_ENTER_PROGMODE_HVSP,
                          CMD_ENTER_PROGMODE_HVSP_STK600};
  for (size_t c = 0; c < 2; c++) {
    Session s = fresh();
    hosthal::clearEvents();
    uint8_t seq = 0x50;
    for (size_t len = 1; len <= 8; len++) {
      std::vector<uint8_t> body(len, 0);
      body[0] = cmds[c];
      expectFailedNoActivity(s, seq++, body, cmds[c]);
      CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
    }
    // Valid length with no package keeps the no-package TOUT behavior.
    Session s0 = fresh();
    std::vector<uint8_t> valid = enterBodyDefault();
    valid[0] = cmds[c];
    expectToutNoActivity(s0, 0x60, valid, cmds[c]);
    CHECK_EQ((int)s0.progMode, (int)STK_PROGMODE_NONE);
    CHECK_EQ(s0.STKP_address, (uint32_t)0);
  }
}

TEST_CASE(hvsp_malformed_bodies_rejected_without_activity) {
  Session s = fresh();
  enterHvsp(s);
  uint8_t seq = 0x60;

  // CHIP_ERASE_HVSP: >= 3.
  expectFailedNoActivity(s, seq++, {CMD_CHIP_ERASE_HVSP});
  expectFailedNoActivity(s, seq++, {CMD_CHIP_ERASE_HVSP, 0});

  // PROGRAM_FLASH_HVSP: >= 5, even size, 5+size <= msgLength.
  expectFailedNoActivity(s, seq++, {CMD_PROGRAM_FLASH_HVSP});
  expectFailedNoActivity(s, seq++,
                         {CMD_PROGRAM_FLASH_HVSP, 0, 2, 0x81});
  expectFailedNoActivity(
      s, seq++, {CMD_PROGRAM_FLASH_HVSP, 0, 1, 0x81, 0, 0xAA});
  expectFailedNoActivity(
      s, seq++, {CMD_PROGRAM_FLASH_HVSP, 0, 2, 0x81, 0, 0xAA});
  expectFailedNoActivity(
      s, seq++, {CMD_PROGRAM_FLASH_HVSP, 0x01, 0x04, 0x81, 0, 1, 2, 3});
  expectFailedNoActivity(
      s, seq++, {CMD_PROGRAM_FLASH_HVSP, 0xFF, 0xFF, 0x81, 0});

  // READ_FLASH_HVSP: >= 3, even, <= 272 (response body size+3 <= 275).
  expectFailedNoActivity(s, seq++, {CMD_READ_FLASH_HVSP});
  expectFailedNoActivity(s, seq++, {CMD_READ_FLASH_HVSP, 0});
  expectFailedNoActivity(s, seq++, {CMD_READ_FLASH_HVSP, 0, 1});
  expectFailedNoActivity(s, seq++, {CMD_READ_FLASH_HVSP, 0x01, 0x11});
  expectFailedNoActivity(s, seq++, {CMD_READ_FLASH_HVSP, 0x01, 0x12});

  // PROGRAM_EEPROM_HVSP: >= 5, 5+size <= msgLength.
  expectFailedNoActivity(s, seq++, {CMD_PROGRAM_EEPROM_HVSP});
  expectFailedNoActivity(s, seq++,
                         {CMD_PROGRAM_EEPROM_HVSP, 0, 1, 0x81});
  expectFailedNoActivity(
      s, seq++, {CMD_PROGRAM_EEPROM_HVSP, 0, 2, 0x81, 0, 0xAA});
  expectFailedNoActivity(
      s, seq++, {CMD_PROGRAM_EEPROM_HVSP, 0xFF, 0xFF, 0x81, 0});

  // READ_EEPROM_HVSP: >= 3, <= 272 (no even-length restriction).
  expectFailedNoActivity(s, seq++, {CMD_READ_EEPROM_HVSP});
  expectFailedNoActivity(s, seq++, {CMD_READ_EEPROM_HVSP, 0});
  expectFailedNoActivity(s, seq++, {CMD_READ_EEPROM_HVSP, 0x01, 0x11});
  expectFailedNoActivity(s, seq++, {CMD_READ_EEPROM_HVSP, 0x01, 0x12});

  // PROGRAM_FUSE_HVSP: >= 4, fuse addr 0..2 only.
  expectFailedNoActivity(s, seq++, {CMD_PROGRAM_FUSE_HVSP});
  expectFailedNoActivity(s, seq++, {CMD_PROGRAM_FUSE_HVSP, 0, 0xE2});
  expectFailedNoActivity(s, seq++, {CMD_PROGRAM_FUSE_HVSP, 3, 0xE2, 0});
  expectFailedNoActivity(s, seq++,
                         {CMD_PROGRAM_FUSE_HVSP, 0xFF, 0xE2, 0});

  // READ_FUSE_HVSP: >= 2, fuse addr 0..2 only.
  expectFailedNoActivity(s, seq++, {CMD_READ_FUSE_HVSP});
  expectFailedNoActivity(s, seq++, {CMD_READ_FUSE_HVSP, 3});
  expectFailedNoActivity(s, seq++, {CMD_READ_FUSE_HVSP, 0xFF});

  // PROGRAM_LOCK_HVSP: >= 4.
  expectFailedNoActivity(s, seq++, {CMD_PROGRAM_LOCK_HVSP});
  expectFailedNoActivity(s, seq++, {CMD_PROGRAM_LOCK_HVSP, 0, 0xFC});

  // READ_SIGNATURE_HVSP: >= 2.
  expectFailedNoActivity(s, seq++, {CMD_READ_SIGNATURE_HVSP});

  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_HVSP);
  CHECK_EQ((int)s.STKError, (int)CMD_READ_SIGNATURE_HVSP);
}

#endif  // SHIELD
