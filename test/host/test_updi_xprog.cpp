/*
  test_updi_xprog.cpp
  Shared XPROG wrapper UPDI tests (both frontends): hasUpdi capability,
  CMD_XPROG_SETMODE UPDI acceptance/JTAG rejection, UPDI SET_PARAM storage and
  validation (NVMCMD_ADDRX, FLPAGESIZE, 12V activation rejection, one-shot
  chip-erase-to-enter), active-session gating and malformed-request checks
  with no pin activity.
*/

#include <vector>

#include "V2commands.h"
#include "config.h"
#include "frontends/frontend.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "test_runner.h"
#include "commands_test_utils.h"
#include "xprog_test_utils.h"
#include "updi_test_utils.h"

using namespace xprogtest;
using namespace upditest;
using cmdtest::expectSimpleResponse;
using cmdtest::fresh;
using cmdtest::hasHardwareActivity;

TEST_CASE(updi_capability_and_setmode) {
  CHECK_EQ(g_frontendCaps.hasUpdi, true);
  CHECK_EQ(g_frontendCaps.hasTpi, true);
  CHECK_EQ(g_frontendCaps.hasPdi, true);
  CHECK_EQ((int)XPRG_MODE_UPDI, 3);

  Session s = fresh();
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0x10, {CMD_XPROG_SETMODE, XPRG_MODE_UPDI});
  expectSimpleResponse(out, 0x10, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_UPDI);
  // Extra trailing request bytes are ignored, matching PDI/TPI.
  out = testutil::send(s, 0x11, {CMD_XPROG_SETMODE, XPRG_MODE_UPDI, 0xAA});
  expectSimpleResponse(out, 0x11, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_UPDI);

  // Unknown modes and missing mode byte stay rejected; mode unchanged.
  // JTAG (1) and DEBUGWIRE (4) are accepted by the shared wrapper.
  const uint8_t badModes[] = {0x05, 0xFF};
  uint8_t seq = 0x12;
  for (uint8_t mode : badModes) {
    out = testutil::send(s, seq, {CMD_XPROG_SETMODE, mode});
    expectSimpleResponse(out, seq, CMD_XPROG_SETMODE, STATUS_CMD_FAILED);
    CHECK_EQ((int)s.STKError, CMD_XPROG_SETMODE);
    CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_UPDI);
    seq++;
  }
  out = testutil::send(s, seq, {CMD_XPROG_SETMODE});
  expectSimpleResponse(out, seq, CMD_XPROG_SETMODE, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_UPDI);

  out = testutil::send(s, 0x20, {CMD_XPROG_SETMODE, XPRG_MODE_TPI});
  expectSimpleResponse(out, 0x20, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_TPI);
  CHECK(!hasHardwareActivity());
}

TEST_CASE(updi_set_param_storage_and_validation) {
  Session s = fresh();  // shared SET_PARAM independent of selected mode
  CHECK_EQ((int)s.xprogUpdiNvmBase, 0x1000);
  CHECK_EQ((int)s.xprogFlashPageSize, 64);
  CHECK_EQ((int)s.xprogEepPageSize, 32);
  CHECK_EQ((int)s.xprogUpdiNvmVer, 0xFF);
  CHECK_EQ((int)s.xprogUpdiFlags, 0);
  hosthal::clearEvents();

  std::vector<uint8_t> out = testutil::send(
      s, 0x30, param16Body(XPRG_PARAM_NVMCMD_ADDRX, 0x2000));
  expectXprog(out, 0x30, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogUpdiNvmBase, 0x2000);

  out = testutil::send(s, 0x31, param16Body(XPRG_PARAM_FLPAGESIZE, 0x0100));
  expectXprog(out, 0x31, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogFlashPageSize, 256);

  out = testutil::send(s, 0x32, param16Body(XPRG_PARAM_EEPPAGESIZE, 0x0040));
  expectXprog(out, 0x32, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogEepPageSize, 64);

  // 12 V UPDI activation one-shot flag: 1 arms, 0 clears, others rejected.
  out = testutil::send(
      s, 0x33, param8Body(XPRG_PARAM_12V_UPDI_ACTIVATION, 1));
  expectXprog(out, 0x33, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK((s.xprogUpdiFlags & XPROG_UPDI_FLAG_12V_ACTIVATION) != 0);
  out = testutil::send(
      s, 0x34, param8Body(XPRG_PARAM_12V_UPDI_ACTIVATION, 0));
  expectXprog(out, 0x34, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK((s.xprogUpdiFlags & XPROG_UPDI_FLAG_12V_ACTIVATION) == 0);
  out = testutil::send(
      s, 0x35, param8Body(XPRG_PARAM_12V_UPDI_ACTIVATION, 2));
  expectXprog(out, 0x35, XPRG_CMD_SET_PARAM, XPRG_ERR_ILLEGAL_PARAM);

  // 12 V pulse width parameter (100..1000 us, default 500, 2-byte BE).
  CHECK_EQ((int)s.xprogUpdiHvPulseUs, 500);
  out = testutil::send(
      s, 0x36, param16Body(XPRG_PARAM_UPDI_HV_PULSE_US, 1000));
  expectXprog(out, 0x36, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogUpdiHvPulseUs, 1000);
  out = testutil::send(
      s, 0x37, param16Body(XPRG_PARAM_UPDI_HV_PULSE_US, 99));
  expectXprog(out, 0x37, XPRG_CMD_SET_PARAM, XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(
      s, 0x38, param16Body(XPRG_PARAM_UPDI_HV_PULSE_US, 1001));
  expectXprog(out, 0x38, XPRG_CMD_SET_PARAM, XPRG_ERR_ILLEGAL_PARAM);
  CHECK_EQ((int)s.xprogUpdiHvPulseUs, 1000);
  out = testutil::send(
      s, 0x39, param16Body(XPRG_PARAM_UPDI_HV_PULSE_US, 100));
  expectXprog(out, 0x39, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogUpdiHvPulseUs, 100);
  // Restore the default pulse width for any later checks in this test.
  out = testutil::send(
      s, 0x3A, param16Body(XPRG_PARAM_UPDI_HV_PULSE_US, 500));
  expectXprog(out, 0x3A, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogUpdiHvPulseUs, 500);

  // One-shot chip-erase-to-enter flag.
  out = testutil::send(
      s, 0x36, param8Body(XPRG_PARAM_CHIP_ERASE_TO_ENTER, 1));
  expectXprog(out, 0x36, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK((s.xprogUpdiFlags & XPROG_UPDI_FLAG_CHIP_ERASE_TO_ENTER) != 0);
  out = testutil::send(
      s, 0x37, param8Body(XPRG_PARAM_CHIP_ERASE_TO_ENTER, 0));
  expectXprog(out, 0x37, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK((s.xprogUpdiFlags & XPROG_UPDI_FLAG_CHIP_ERASE_TO_ENTER) == 0);
  out = testutil::send(
      s, 0x38, param8Body(XPRG_PARAM_CHIP_ERASE_TO_ENTER, 2));
  expectXprog(out, 0x38, XPRG_CMD_SET_PARAM, XPRG_ERR_ILLEGAL_PARAM);

  // Unknown, wrong length and truncated parameters -> FAILED, no mutation.
  out = testutil::send(s, 0x39,
                       {CMD_XPROG, XPRG_CMD_SET_PARAM, 0x09, 0x00, 0x00});
  expectXprog(out, 0x39, XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
  const uint8_t savedBaseHi = (uint8_t)(s.xprogUpdiNvmBase >> 8);
  const std::vector<std::vector<uint8_t> > bad = {
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_NVMCMD_ADDRX, 0x12},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_NVMCMD_ADDRX,
       0x12, 0x34, 0x56},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_FLPAGESIZE, 0x20},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_FLPAGESIZE,
       0x00, 0x20, 0x99},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_12V_UPDI_ACTIVATION},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_CHIP_ERASE_TO_ENTER},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_CHIP_ERASE_TO_ENTER,
       0x01, 0x00},
      {CMD_XPROG, XPRG_CMD_SET_PARAM},
  };
  uint8_t seq = 0x40;
  for (const std::vector<uint8_t>& body : bad) {
    out = testutil::send(s, seq, body);
    expectXprog(out, seq, XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
    seq++;
  }
  CHECK_EQ((int)(s.xprogUpdiNvmBase >> 8), (int)savedBaseHi);
  CHECK_EQ((int)s.xprogUpdiNvmBase, 0x2000);
  CHECK_EQ((int)s.xprogFlashPageSize, 256);
  CHECK_EQ((int)s.xprogEepPageSize, 64);
  CHECK((s.xprogUpdiFlags & XPROG_UPDI_FLAG_CHIP_ERASE_TO_ENTER) == 0);
  CHECK(!hasHardwareActivity());
}

TEST_CASE(updi_gating_malformed_and_unsupported_requests) {
  Session s = fresh();
  std::vector<uint8_t> out =
      testutil::send(s, 0x50, {CMD_XPROG_SETMODE, XPRG_MODE_UPDI});
  expectSimpleResponse(out, 0x50, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  hosthal::clearEvents();

  // LEAVE is safe/idempotent before ENTER and touches no pins.
  out = testutil::send(s, 0x51, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  expectXprog(out, 0x51, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK(!hasHardwareActivity());

  // Data commands require an active UPDI session.
  const std::vector<std::vector<uint8_t> > gated = {
      eraseBody(XPRG_ERASE_CHIP, 0),
      writeBody(XPRG_MEM_TYPE_DATA, 0, 0x1000, {0x12}),
      readBody(XPRG_MEM_TYPE_DATA, 0x1000, 1),
      {CMD_XPROG, XPRG_CMD_CRC, XPRG_CRC_APP},
  };
  uint8_t seq = 0x52;
  for (const std::vector<uint8_t>& body : gated) {
    expectXprogNoActivity(s, seq++, body, body[1], XPRG_ERR_FAILED);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  }

  // Malformed UPDI requests are rejected before any pin activity.
  const std::vector<std::vector<uint8_t> > malformed = {
      {CMD_XPROG, XPRG_CMD_ERASE, XPRG_ERASE_CHIP, 0, 0, 0},
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_DATA, 0,
       0, 0, 0, 0, 0, 0},
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_DATA, 0,
       0, 0, 0, 0, 0, 1},  // missing data byte
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_DATA, 0,
       0, 0, 0, 0, 1, 1, 0},  // len 257
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_DATA, 0,
       0, 0, 0, 0, 0, 0},  // len 0
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_FACTORY_CALIBRATION, 0,
       0, 0, 0, 0, 0, 1, 0},
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_SIB, 0,
       0, 0, 0, 0, 0, 1, 0},
      {CMD_XPROG, XPRG_CMD_READ_MEM, XPRG_MEM_TYPE_DATA, 0, 0, 0, 0, 0},
      {CMD_XPROG, XPRG_CMD_READ_MEM, XPRG_MEM_TYPE_DATA,
       0, 0, 0, 0, 1, 1},  // len 257
      {CMD_XPROG, XPRG_CMD_READ_MEM, 0x09, 0, 0, 0, 0, 0, 1},
      {CMD_XPROG, 0x7F, 0x00},
  };
  for (const std::vector<uint8_t>& body : malformed) {
    expectXprogNoActivity(s, seq++, body, body[1], XPRG_ERR_FAILED);
  }

  // TPI/PDI still behave after UPDI mode selection changes.
  out = testutil::send(s, 0x60, {CMD_XPROG_SETMODE, XPRG_MODE_PDI});
  expectSimpleResponse(out, 0x60, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  expectXprogNoActivity(s, 0x61, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE},
                        XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_FAILED);
}
