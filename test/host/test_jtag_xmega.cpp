/*
  test_jtag_xmega.cpp
  XMEGA JTAG (XPRG_MODE_JTAG default/XPROG-standard variant) tests via the
  bit-level FakeXmegaJtagTarget on both frontends: IDCODE, PDICOM framing
  (9-bit data+parity, EMPTY/DELAY/BREAK), ENTER/LEAVE, NVMBASE/EEPPAGESIZE,
  erase, flash/EEPROM/fuse/lock/usersig write+read, CRC, malformed/gating,
  timeout and pin/VCC safety.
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
#include "xprog_test_utils.h"
#include "jtag_test_utils.h"
#include "fake_xmega_jtag_target.h"

using namespace jtagtest;
using cmdtest::fresh;
using cmdtest::hasHardwareActivity;

TEST_CASE(jtag_xmega_enter_leave_idcode_and_framing) {
  Session s = fresh();
  FakeXmegaJtagTarget target;
  setModeJtag(s, 0x10);
  CHECK_EQ((int)s.xprogJtagVariant, (int)XPRG_JTAG_VARIANT_XMEGA);
  target.attach();
  std::vector<uint8_t> out =
      testutil::send(s, 0x11, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, 0x11, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_JTAG);
  CHECK_EQ(s.jtagIdcode, target.idcode());
  CHECK_EQ(target.breakFrames(), 2);
  CHECK_EQ(target.parityErrors(), 0);
  CHECK(target.nvmen());
  CHECK_EQ((int)target.lastIrSeen(), (int)FakeXmegaJtagTarget::kIrPdicomm);
  CHECK(target.pdicomFrames() > 0);
  CHECK_EQ((int)target.resetReg(), 0x59);

  out = testutil::send(s, 0x12, {CMD_XPROG, XPRG_CMD_JTAG_GET_IDCODE});
  uint32_t id = target.idcode();
  xprogtest::expectXprog(out, 0x12, XPRG_CMD_JTAG_GET_IDCODE, XPRG_ERR_OK,
                         {(uint8_t)(id >> 24), (uint8_t)(id >> 16),
                          (uint8_t)(id >> 8), (uint8_t)id});
  out = testutil::send(s, 0x13, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  xprogtest::expectXprog(out, 0x13, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK(target.resetCleared());
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TCK));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TMS));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TDI));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TDO));
  CHECK(!target.vccEverOutput());

  // Bad IDCODE (LSB=0 / wrong manufacturer) fails ENTER without pin drive.
  Session s2 = fresh();
  FakeXmegaJtagTarget bad;
  bad.setIdcode((0x974Cu << 12) | (0x01Fu << 1));
  setModeJtag(s2, 0x20);
  bad.attach();
  out = testutil::send(s2, 0x21, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, 0x21, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_FAILED);
  CHECK_EQ((int)s2.progMode, (int)STK_PROGMODE_NONE);
  CHECK(!bad.vccEverOutput());
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TCK));
}

TEST_CASE(jtag_xmega_erase_write_read_flash_eeprom_fuse_lock_usersig_crc) {
  Session s = fresh();
  FakeXmegaJtagTarget target;
  target.setEepPageSize(16);
  const uint32_t nvm = 0x01000200;
  target.setNvmBase(nvm);
  setModeJtag(s, 0x30);
  std::vector<uint8_t> out =
      testutil::send(s, 0x31,
                     {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_NVMBASE,
                      0x01, 0x00, 0x02, 0x00});
  xprogtest::expectXprog(out, 0x31, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(s, 0x32, param16Body(XPRG_PARAM_EEPPAGESIZE, 16));
  xprogtest::expectXprog(out, 0x32, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  target.attach();
  out = testutil::send(s, 0x33, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, 0x33, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);

  // Chip erase, then flash page write/read/verify (256 bytes).
  target.setMem(FakeXmegaJtagTarget::kAppBase + 4, 0x42);
  out = testutil::send(s, 0x34, eraseBody(XPRG_ERASE_CHIP, 0));
  xprogtest::expectXprog(out, 0x34, XPRG_CMD_ERASE, XPRG_ERR_OK);
  CHECK_EQ(target.chipEraseCount(), 1);
  CHECK_EQ((int)target.mem(FakeXmegaJtagTarget::kAppBase + 4), 0xFF);
  std::vector<uint8_t> page(256);
  for (int i = 0; i < 256; i++) page[i] = (uint8_t)(0xA0 ^ i);
  out = testutil::send(
      s, 0x35, writeBody(XPRG_MEM_TYPE_APPL,
                         XPRG_WRITE_MODE_ERASE | XPRG_WRITE_MODE_WRITE,
                         FakeXmegaJtagTarget::kAppBase, page));
  xprogtest::expectXprog(out, 0x35, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ(target.pageWriteCount(), 1);
  std::vector<uint8_t> got =
      readMem(s, 0x36, XPRG_MEM_TYPE_APPL, FakeXmegaJtagTarget::kAppBase,
              256);
  CHECK_BYTES_EQ(got, page);
  CHECK_EQ(target.parityErrors(), 0);

  // Erase application page and verify blank.
  out = testutil::send(
      s, 0x37,
      eraseBody(XPRG_ERASE_APP_PAGE, FakeXmegaJtagTarget::kAppBase));
  xprogtest::expectXprog(out, 0x37, XPRG_CMD_ERASE, XPRG_ERR_OK);
  CHECK_EQ((int)target.mem(FakeXmegaJtagTarget::kAppBase), 0xFF);

  // EEPROM page (16 bytes) write/read.
  std::vector<uint8_t> eedata(16);
  for (int i = 0; i < 16; i++) eedata[i] = (uint8_t)(0x30 + i);
  out = testutil::send(
      s, 0x38, writeBody(XPRG_MEM_TYPE_EEPROM,
                         XPRG_WRITE_MODE_ERASE | XPRG_WRITE_MODE_WRITE,
                         FakeXmegaJtagTarget::kEepromBase + 0x10, eedata));
  xprogtest::expectXprog(out, 0x38, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  got = readMem(s, 0x39, XPRG_MEM_TYPE_EEPROM,
                FakeXmegaJtagTarget::kEepromBase + 0x10, 16);
  CHECK_BYTES_EQ(got, eedata);

  // User signature row write/read.
  out = testutil::send(
      s, 0x3A, writeBody(XPRG_MEM_TYPE_USERSIG, XPRG_WRITE_MODE_WRITE,
                         FakeXmegaJtagTarget::kUsersigBase, {1, 2, 3, 4}));
  xprogtest::expectXprog(out, 0x3A, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  got = readMem(s, 0x3B, XPRG_MEM_TYPE_USERSIG,
                FakeXmegaJtagTarget::kUsersigBase, 4);
  CHECK_BYTES_EQ(got, std::vector<uint8_t>({1, 2, 3, 4}));

  // Fuse and lock byte writes/reads (non-paged NVM commands).
  out = testutil::send(
      s, 0x3C, writeBody(XPRG_MEM_TYPE_FUSE, 0,
                         FakeXmegaJtagTarget::kFuseBase + 2, {0xAB}));
  xprogtest::expectXprog(out, 0x3C, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  got = readMem(s, 0x3D, XPRG_MEM_TYPE_FUSE,
                FakeXmegaJtagTarget::kFuseBase + 2, 1);
  CHECK_BYTES_EQ(got, std::vector<uint8_t>({0xAB}));
  out = testutil::send(
      s, 0x3E, writeBody(XPRG_MEM_TYPE_LOCKBITS, 0,
                         FakeXmegaJtagTarget::kLockBase, {0xFC}));
  xprogtest::expectXprog(out, 0x3E, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.mem(FakeXmegaJtagTarget::kLockBase), 0xFC);

  // CRC response byte order (DAT2, DAT0, DAT1).
  target.setCrcResult(0x34, 0x12, 0x56);
  out = testutil::send(s, 0x3F, {CMD_XPROG, XPRG_CMD_CRC, XPRG_CRC_APP});
  xprogtest::expectXprog(out, 0x3F, XPRG_CMD_CRC, XPRG_ERR_OK,
                         {0x56, 0x34, 0x12});
  CHECK_EQ((int)target.lastNvmCmd(), 0x38);
  CHECK(!target.vccEverOutput());
}

TEST_CASE(jtag_xmega_gating_malformed_delay_and_errors) {
  Session s = fresh();
  FakeXmegaJtagTarget target;
  setModeJtag(s, 0x40);
  target.attach();
  hosthal::clearEvents();
  const std::vector<std::vector<uint8_t>> gated = {
      {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE},
      eraseBody(XPRG_ERASE_CHIP, 0),
      writeBody(XPRG_MEM_TYPE_APPL, 3, FakeXmegaJtagTarget::kAppBase, {1}),
      readBody(XPRG_MEM_TYPE_APPL, FakeXmegaJtagTarget::kAppBase, 1),
      {CMD_XPROG, XPRG_CMD_CRC, XPRG_CRC_APP},
  };
  uint8_t seq = 0x41;
  for (const std::vector<uint8_t>& body : gated) {
    xprogtest::expectXprogNoActivity(s, seq++, body, body[1],
                                     XPRG_ERR_FAILED);
  }
  std::vector<uint8_t> out =
      testutil::send(s, 0x46, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, 0x46, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  target.setMem(FakeXmegaJtagTarget::kAppBase + 1, 0x77);

  hosthal::clearEvents();
  const uint32_t framesBefore = (uint32_t)target.pdicomFrames();
  const std::vector<std::vector<uint8_t>> malformed = {
      {CMD_XPROG, XPRG_CMD_ERASE, XPRG_ERASE_CHIP, 0, 0, 0},
      eraseBody(XPRG_ERASE_CONFIG, 0),
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_APPL, 0,
       0, 0, 0, 0, 0, 0},  // len 0
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_APPL, 0,
       0, 0, 0, 0, 1, 1, 0},  // missing data
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_APPL, 0,
       0, 0, 0, 0, 1, 1, 0xFF},  // len 257
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_FACTORY_CALIBRATION, 0,
       0, 0, 0, 0, 0, 1, 0},
      {CMD_XPROG, XPRG_CMD_READ_MEM, XPRG_MEM_TYPE_APPL, 0, 0, 0, 0, 0},
      {CMD_XPROG, XPRG_CMD_READ_MEM, XPRG_MEM_TYPE_APPL,
       0, 0, 0, 0, 1, 1},  // len 257
      {CMD_XPROG, 0x7F, 0x00},
  };
  for (const std::vector<uint8_t>& body : malformed) {
    xprogtest::expectXprogNoActivity(s, seq++, body, body[1],
                                     XPRG_ERR_FAILED);
  }
  CHECK_EQ((uint32_t)target.pdicomFrames(), framesBefore);
  CHECK(!hasHardwareActivity());

  // DELAY frames before a valid read byte are skipped without retransmit.
  target.setDelayFrames(3);
  std::vector<uint8_t> got =
      readMem(s, 0x60, XPRG_MEM_TYPE_APPL,
              FakeXmegaJtagTarget::kAppBase + 1, 1);
  CHECK_BYTES_EQ(got, std::vector<uint8_t>({0x77}));
  CHECK(target.delayFramesSent() >= 3);
  target.setDelayFrames(0);

  // Excessive DELAY frames -> bounded TIMEOUT.
  target.setDelayFrames(10000);
  out = testutil::send(
      s, 0x61, readBody(XPRG_MEM_TYPE_APPL,
                        FakeXmegaJtagTarget::kAppBase + 1, 1));
  xprogtest::expectXprog(out, 0x61, XPRG_CMD_READ_MEM, XPRG_ERR_TIMEOUT);
  target.setDelayFrames(0);

  // Missing response / EMPTY frame -> FAILED.
  target.setDropReads(true);
  out = testutil::send(
      s, 0x62, readBody(XPRG_MEM_TYPE_APPL,
                        FakeXmegaJtagTarget::kAppBase + 1, 1));
  xprogtest::expectXprog(out, 0x62, XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
  target.setDropReads(false);

  out = testutil::send(s, 0x63, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  xprogtest::expectXprog(out, 0x63, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK(!target.vccEverOutput());

  // Key rejected -> ENTER times out polling NVMEN and releases pins.
  Session s2 = fresh();
  FakeXmegaJtagTarget noKey;
  noKey.setKeyAllowed(false);
  setModeJtag(s2, 0x70);
  noKey.attach();
  out = testutil::send(s2, 0x72, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, 0x72, XPRG_CMD_ENTER_PROGMODE,
                         XPRG_ERR_TIMEOUT);
  CHECK_EQ((int)s2.progMode, (int)STK_PROGMODE_NONE);
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TCK));
  CHECK(!noKey.vccEverOutput());
}

TEST_CASE(jtag_xmega_half_us_param_controls_tap_clocks) {
  Session s = fresh();
  FakeXmegaJtagTarget target;
  setModeJtag(s, 0x80);
  std::vector<uint8_t> out =
      testutil::send(s, 0x81, param8Body(XPRG_PARAM_JTAG_HALF_US, 5));
  xprogtest::expectXprog(out, 0x81, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogJtagHalfUs, 5);
  target.attach();
  hosthal::clearEvents();
  out = testutil::send(s, 0x82, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, 0x82, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ(s.jtagIdcode, target.idcode());
  CHECK(!hosthal::delayEvents().empty());
  for (const hosthal::DelayEvent& d : hosthal::delayEvents()) {
    CHECK_EQ(d.value, (uint32_t)5);
  }
  CHECK_EQ(s.xprogJtagHalfUs, 5);
  // Vendor IDCODE query while the session is active (no extra TAP clocks).
  uint32_t id = target.idcode();
  out = testutil::send(s, 0x83, {CMD_XPROG, XPRG_CMD_JTAG_GET_IDCODE});
  xprogtest::expectXprog(out, 0x83, XPRG_CMD_JTAG_GET_IDCODE, XPRG_ERR_OK,
                         {(uint8_t)(id >> 24), (uint8_t)(id >> 16),
                          (uint8_t)(id >> 8), (uint8_t)id});
  hosthal::clearEvents();
  out = testutil::send(s, 0x84, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  xprogtest::expectXprog(out, 0x84, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK(!hosthal::delayEvents().empty());
  for (const hosthal::DelayEvent& d : hosthal::delayEvents()) {
    CHECK_EQ(d.value, (uint32_t)5);
  }
  CHECK(target.resetCleared());
  CHECK(!target.vccEverOutput());
}
