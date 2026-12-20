/*
  test_xprog_wrapper.cpp
  Shared XPROG wrapper tests: CMD_XPROG_SETMODE validation, CMD_XPROG framing
  and unknown subcommands, PDI/unsupported dispatch (PDI engine arrives next
  branch), TPI CRC unsupported, shared SET_PARAM storage/validation, and bare
  build rejection/compile-out behavior for 0x50/0x51.
*/

#include <vector>

#include "V2commands.h"
#include "config.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "test_runner.h"
#include "commands_test_utils.h"
#include "xprog_test_utils.h"

using namespace xprogtest;
using cmdtest::expectSimpleResponse;
using cmdtest::fresh;
using cmdtest::hasHardwareActivity;

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560

TEST_CASE(xprog_bare_rejects_xprog_commands) {
  Session s = fresh();
  const std::vector<std::vector<uint8_t> > cases = {
      {CMD_XPROG},
      {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE},
      {CMD_XPROG, XPRG_CMD_ERASE, XPRG_ERASE_CHIP, 0, 0, 0, 0},
      {CMD_XPROG, XPRG_CMD_READ_MEM, XPRG_MEM_TYPE_APPL, 0, 0, 0, 0, 0, 1},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_NVMCMD_ADDR, 0x33},
      {CMD_XPROG_SETMODE},
      {CMD_XPROG_SETMODE, XPRG_MODE_PDI},
      {CMD_XPROG_SETMODE, XPRG_MODE_TPI},
  };
  uint8_t seq = 0x30;
  for (const std::vector<uint8_t>& body : cases) {
    hosthal::clearEvents();
    std::vector<uint8_t> out = testutil::send(s, seq, body);
    const uint8_t cmd = body[0];
    CHECK(testutil::frameIsValid(out));
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{cmd, STATUS_CMD_FAILED}));
    CHECK_EQ((int)s.STKError, (int)cmd);
    CHECK(!hasHardwareActivity());
    CHECK_EQ((int)s.xprogMode, 0);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
    seq++;
  }
}

#endif  // BARE

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

TEST_CASE(xprog_setmode_validation) {
  Session s = fresh();
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_PDI);
  hosthal::clearEvents();

  // Accepted modes: PDI (0) and TPI (2). Extra trailing bytes are ignored.
  std::vector<uint8_t> out =
      testutil::send(s, 0x40, {CMD_XPROG_SETMODE, XPRG_MODE_TPI});
  expectSimpleResponse(out, 0x40, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_TPI);
  out = testutil::send(s, 0x41, {CMD_XPROG_SETMODE, XPRG_MODE_PDI});
  expectSimpleResponse(out, 0x41, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_PDI);
  out = testutil::send(s, 0x42, {CMD_XPROG_SETMODE, XPRG_MODE_TPI, 0xAA});
  expectSimpleResponse(out, 0x42, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_TPI);

  // JTAG, other modes, and missing mode byte are rejected; mode unchanged.
  const uint8_t badModes[] = {XPRG_MODE_JTAG, 0x03, 0xFF};
  uint8_t seq = 0x43;
  for (uint8_t mode : badModes) {
    out = testutil::send(s, seq, {CMD_XPROG_SETMODE, mode});
    expectSimpleResponse(out, seq, CMD_XPROG_SETMODE, STATUS_CMD_FAILED);
    CHECK_EQ((int)s.STKError, CMD_XPROG_SETMODE);
    CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_TPI);
    seq++;
  }
  out = testutil::send(s, seq, {CMD_XPROG_SETMODE});
  expectSimpleResponse(out, seq, CMD_XPROG_SETMODE, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_XPROG_SETMODE);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_TPI);
  CHECK(!hasHardwareActivity());
}

TEST_CASE(xprog_framing_unknown_subcmd_and_pdi_gating) {
  Session s = fresh();  // default xprogMode = PDI (0)
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_PDI);

  // Missing subcommand byte: framing echoes subcmd 0 with XPRG_ERR_FAILED.
  expectXprogNoActivity(s, 0x50, {CMD_XPROG}, 0x00, XPRG_ERR_FAILED);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);

  // Unknown subcommand -> [0x50, subcmd, XPRG_ERR_FAILED].
  expectXprogNoActivity(s, 0x51, {CMD_XPROG, 0x7F}, 0x7F,
                        XPRG_ERR_FAILED);
  expectXprogNoActivity(s, 0x52, {CMD_XPROG, 0xFF, 0x12}, 0xFF,
                        XPRG_ERR_FAILED);

  // PDI mode selected (default): data/control commands require an active
  // PDI session (ENTER); before ENTER they fail with no pin activity.
  const std::vector<std::vector<uint8_t> > pdiCmds = {
      {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE},
      {CMD_XPROG, XPRG_CMD_ERASE, XPRG_ERASE_CHIP, 0, 0, 0, 0},
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_APPL, 0x02,
       0, 0, 0, 0, 0, 0},
      {CMD_XPROG, XPRG_CMD_READ_MEM, XPRG_MEM_TYPE_APPL, 0, 0, 0, 0, 0, 0},
      {CMD_XPROG, XPRG_CMD_CRC, XPRG_CRC_APP},
  };
  uint8_t seq = 0x60;
  for (const std::vector<uint8_t>& body : pdiCmds) {
    expectXprogNoActivity(s, seq++, body, body[1], XPRG_ERR_FAILED);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  }

  // Explicit SETMODE PDI keeps the same gating; ENTER itself is covered by
  // the PDI PHY/NVM suites with the fake XMEGA target.
  std::vector<uint8_t> out =
      testutil::send(s, 0x68, {CMD_XPROG_SETMODE, XPRG_MODE_PDI});
  expectSimpleResponse(out, 0x68, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  expectXprogNoActivity(s, 0x69, {CMD_XPROG, XPRG_CMD_CRC, XPRG_CRC_APP},
                        XPRG_CMD_CRC, XPRG_ERR_FAILED);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
}
TEST_CASE(xprog_tpi_crc_unsupported_and_validation) {
  Session s = fresh();
  std::vector<uint8_t> out =
      testutil::send(s, 0x70, {CMD_XPROG_SETMODE, XPRG_MODE_TPI});
  expectSimpleResponse(out, 0x70, CMD_XPROG_SETMODE, STATUS_CMD_OK);

  // TPI does not support CRC; valid/malformed lengths both FAILED.
  expectXprogNoActivity(s, 0x71, {CMD_XPROG, XPRG_CMD_CRC, XPRG_CRC_APP},
                        XPRG_CMD_CRC, XPRG_ERR_FAILED);
  expectXprogNoActivity(s, 0x72, {CMD_XPROG, XPRG_CMD_CRC}, XPRG_CMD_CRC,
                        XPRG_ERR_FAILED);
  expectXprogNoActivity(s, 0x73, {CMD_XPROG, XPRG_CMD_CRC, 0xFF, 0x00},
                        XPRG_CMD_CRC, XPRG_ERR_FAILED);

  // Valid TPI data commands before ENTER are rejected without pin activity.
  expectXprogNoActivity(s, 0x74,
                        {CMD_XPROG, XPRG_CMD_ERASE, XPRG_ERASE_CHIP,
                         0x12, 0x34, 0x56, 0x78},
                        XPRG_CMD_ERASE, XPRG_ERR_FAILED);
  expectXprogNoActivity(s, 0x75,
                        {CMD_XPROG, XPRG_CMD_READ_MEM, XPRG_MEM_TYPE_APPL,
                         0, 0, 0, 0, 0, 1},
                        XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
}

TEST_CASE(xprog_set_param_shared) {
  Session s = fresh();  // default PDI mode: SET_PARAM is shared/protocol-level
  CHECK_EQ(s.xprogNvmBase, (uint32_t)0x010001C0);
  CHECK_EQ((int)s.xprogEepPageSize, 32);
  CHECK_EQ((int)s.xprogNvmCmdReg, 0x33);
  CHECK_EQ((int)s.xprogNvmCsrReg, 0x32);

  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(
      s, 0x80,
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_NVMBASE,
       0xAB, 0xCD, 0xEF, 0x01});
  expectXprog(out, 0x80, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ(s.xprogNvmBase, (uint32_t)0xABCDEF01);

  out = testutil::send(s, 0x81,
                       {CMD_XPROG, XPRG_CMD_SET_PARAM,
                        XPRG_PARAM_EEPPAGESIZE, 0x01, 0x00});
  expectXprog(out, 0x81, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogEepPageSize, 256);

  out = testutil::send(s, 0x82,
                       {CMD_XPROG, XPRG_CMD_SET_PARAM,
                        XPRG_PARAM_NVMCMD_ADDR, 0x31});
  expectXprog(out, 0x82, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogNvmCmdReg, 0x31);

  out = testutil::send(s, 0x83,
                       {CMD_XPROG, XPRG_CMD_SET_PARAM,
                        XPRG_PARAM_NVMCSR_ADDR, 0x30});
  expectXprog(out, 0x83, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogNvmCsrReg, 0x30);

  // UNKNOWN_1: 2 bytes accepted and discarded; stores nothing.
  out = testutil::send(s, 0x84,
                       {CMD_XPROG, XPRG_CMD_SET_PARAM,
                        XPRG_PARAM_UNKNOWN_1, 0x12, 0x34});
  expectXprog(out, 0x84, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ(s.xprogNvmBase, (uint32_t)0xABCDEF01);
  CHECK_EQ((int)s.xprogEepPageSize, 256);
  CHECK_EQ((int)s.xprogNvmCmdReg, 0x31);
  CHECK_EQ((int)s.xprogNvmCsrReg, 0x30);

  // Unknown parameter -> FAILED.
  out = testutil::send(s, 0x85,
                       {CMD_XPROG, XPRG_CMD_SET_PARAM, 0x06, 0x00, 0x00});
  expectXprog(out, 0x85, XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);

  // Missing param byte and truncated values -> FAILED, no partial writes.
  const std::vector<std::vector<uint8_t> > truncated = {
      {CMD_XPROG, XPRG_CMD_SET_PARAM},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_NVMBASE, 0x11, 0x22, 0x33},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_NVMBASE,
       0xFF, 0xFF, 0xFF, 0xFF, 0xFF},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_EEPPAGESIZE, 0x12},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_EEPPAGESIZE, 0x12, 0x34, 0x56},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_NVMCMD_ADDR},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_NVMCSR_ADDR},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_UNKNOWN_1, 0x12},
  };
  uint8_t seq = 0x86;
  for (const std::vector<uint8_t>& body : truncated) {
    out = testutil::send(s, seq, body);
    expectXprog(out, seq, XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
    seq++;
  }
  CHECK_EQ(s.xprogNvmBase, (uint32_t)0xABCDEF01);
  CHECK_EQ((int)s.xprogEepPageSize, 256);
  CHECK_EQ((int)s.xprogNvmCmdReg, 0x31);
  CHECK_EQ((int)s.xprogNvmCsrReg, 0x30);
  CHECK(!hasHardwareActivity());
}

#endif  // SHIELD
