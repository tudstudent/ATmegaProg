/*
  test_jtag_tap_classic.cpp
  JTAG TAP primitives + classic AVR JTAG host tests on both frontends:
  capability/SETMODE/SET_PARAM, TAP reset/IDCODE/IR/DR scans, enter/leave,
  PROG_ENABLE magic, chip erase, flash page load/write/read/verify,
  EEPROM/fuse/lock/signature/OSCCAL read/write, timeout and malformed
  validation without pin activity, pin/VCC safety.
*/

#include <vector>

#include "V2commands.h"
#include "config.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "targets/jtag_tap.h"
#include "test_runner.h"
#include "commands_test_utils.h"
#include "xprog_test_utils.h"
#include "jtag_test_utils.h"
#include "fake_jtag_tap.h"

using namespace jtagtest;
using cmdtest::expectSimpleResponse;
using cmdtest::fresh;
using cmdtest::hasHardwareActivity;

namespace {
const uint32_t kClassicId = (0x9702u << 12) | (0x01Fu << 1) | 1u;
const uint32_t kBadId = (0x1234u << 12) | (0x01Fu << 1);  // LSB=0
}  // namespace

TEST_CASE(jtag_pin_map_and_safety_contract) {
  uint8_t port = 0, mask = 0;
  CHECK(frontendLogicalPin(JTAG_PIN_TCK, port, mask));
  CHECK(frontendLogicalPin(JTAG_PIN_TMS, port, mask));
  CHECK(frontendLogicalPin(JTAG_PIN_TDI, port, mask));
  CHECK(frontendLogicalPin(JTAG_PIN_TDO, port, mask));
  CHECK(JTAG_PIN_TCK != JTAG_PIN_TMS);
  CHECK(JTAG_PIN_TMS != JTAG_PIN_TDI);
  CHECK(JTAG_PIN_TDI != JTAG_PIN_TDO);
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  CHECK_EQ((int)JTAG_PIN_TCK, 5);
  CHECK_EQ((int)JTAG_PIN_TMS, 6);
  CHECK_EQ((int)JTAG_PIN_TDI, 7);
  CHECK_EQ((int)JTAG_PIN_TDO, 8);
  CHECK_EQ((int)JTAG_PIN_GND, 40);
  CHECK_EQ((int)JTAG_PIN_VCC, 1);
  CHECK_EQ((int)frontendPinPort(JTAG_PIN_TCK), (int)HAL_PORTF);
  CHECK_EQ((int)frontendPinMask(JTAG_PIN_TCK), (1 << 5));
  CHECK_EQ((int)frontendPinPort(JTAG_PIN_TMS), (int)HAL_PORTF);
  CHECK_EQ((int)frontendPinPort(JTAG_PIN_TDI), (int)HAL_PORTF);
  CHECK_EQ((int)frontendPinPort(JTAG_PIN_TDO), (int)HAL_PORTK);
#else
  CHECK_EQ((int)JTAG_PIN_TCK, 41);
  CHECK_EQ((int)JTAG_PIN_TMS, 42);
  CHECK_EQ((int)JTAG_PIN_TDI, 43);
  CHECK_EQ((int)JTAG_PIN_TDO, 44);
  CHECK_EQ((int)frontendPinPort(JTAG_PIN_TCK), (int)HAL_PORTG);
  CHECK_EQ((int)frontendPinMask(JTAG_PIN_TCK), (1 << 5));
  CHECK_EQ((int)frontendPinPort(JTAG_PIN_TMS), (int)HAL_PORTE);
  CHECK_EQ((int)frontendPinMask(JTAG_PIN_TMS), (1 << 3));
  CHECK_EQ((int)frontendPinPort(JTAG_PIN_TDI), (int)HAL_PORTH);
  CHECK_EQ((int)frontendPinMask(JTAG_PIN_TDI), (1 << 3));
  CHECK_EQ((int)frontendPinPort(JTAG_PIN_TDO), (int)HAL_PORTH);
  CHECK_EQ((int)frontendPinMask(JTAG_PIN_TDO), (1 << 4));
  CHECK(!frontendLogicalPin(JTAG_PIN_VCC, port, mask));
  CHECK(!frontendLogicalPin(JTAG_PIN_GND, port, mask));
  hosthal::reset();
  frontendInit();
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TCK));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TMS));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TDI));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TDO));
  frontendDisconnect();
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TCK));
#endif
  Session s = fresh();
  (void)s;
  FakeClassicJtagTarget target;
  target.attach();
  jtagPinsEnter();
  CHECK(xprogtest::pinDdrBit(JTAG_PIN_TCK));
  CHECK(xprogtest::pinDdrBit(JTAG_PIN_TMS));
  CHECK(xprogtest::pinDdrBit(JTAG_PIN_TDI));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TDO));
  if (frontendLogicalPin(JTAG_PIN_VCC, port, mask)) {
    CHECK_EQ((int)(hosthal::ddrReg(port) & mask), 0);
  }
  CHECK(!target.vccEverOutput());
  jtagPinsLeave();
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TCK));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TMS));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TDI));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TDO));
}

TEST_CASE(jtag_capability_setmode_and_params) {
  CHECK_EQ(g_frontendCaps.hasJtag, true);
  Session s = fresh();
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0x10, {CMD_XPROG_SETMODE, XPRG_MODE_JTAG});
  expectSimpleResponse(out, 0x10, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_JTAG);
  CHECK_EQ((int)s.xprogJtagVariant, (int)XPRG_JTAG_VARIANT_XMEGA);
  CHECK_EQ((int)s.xprogJtagPageSize, 256);
  CHECK_EQ((int)s.xprogJtagPageMode, (int)XPRG_JTAG_PAGE_MODE_VIRTUAL);
  CHECK_EQ((int)s.xprogJtagChainLen, 1);
  CHECK_EQ((int)s.xprogJtagChainPos, 0);
  CHECK_EQ((int)s.xprogJtagHalfUs, 2);

  out = testutil::send(s, 0x11, {CMD_XPROG_SETMODE, 0x05});
  expectSimpleResponse(out, 0x11, CMD_XPROG_SETMODE, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_JTAG);
  out = testutil::send(s, 0x12, {CMD_XPROG_SETMODE});
  expectSimpleResponse(out, 0x12, CMD_XPROG_SETMODE, STATUS_CMD_FAILED);

  out = testutil::send(s, 0x13, param8Body(XPRG_PARAM_JTAG_VARIANT,
                                           XPRG_JTAG_VARIANT_CLASSIC));
  xprogtest::expectXprog(out, 0x13, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogJtagVariant, (int)XPRG_JTAG_VARIANT_CLASSIC);
  out = testutil::send(s, 0x14, param8Body(XPRG_PARAM_JTAG_VARIANT, 0));
  xprogtest::expectXprog(out, 0x14, XPRG_CMD_SET_PARAM,
                         XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(s, 0x15, param8Body(XPRG_PARAM_JTAG_VARIANT, 3));
  xprogtest::expectXprog(out, 0x15, XPRG_CMD_SET_PARAM,
                         XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(s, 0x16, param16Body(XPRG_PARAM_JTAG_PAGESIZE, 64));
  xprogtest::expectXprog(out, 0x16, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogJtagPageSize, 64);
  const uint16_t badSizes[] = {0, 3, 257};
  uint8_t seq = 0x17;
  for (uint16_t sz : badSizes) {
    out = testutil::send(s, seq++, param16Body(XPRG_PARAM_JTAG_PAGESIZE, sz));
    xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                           XPRG_ERR_ILLEGAL_PARAM);
  }
  CHECK(!hasHardwareActivity());
}

TEST_CASE(jtag_tap_primitives_reset_idcode_ir_dr) {
  Session s = fresh();
  FakeClassicJtagTarget target;
  target.attach();
  jtagPinsEnter();
  jtagTapReset(s);
  CHECK_EQ((int)target.tapState(), (int)FakeJtagTap::RTI);
  uint32_t id = 0;
  jtagDrScan(s, 0, 32, &id);
  CHECK_EQ(id, kClassicId);
  CHECK(jtagIdcodeIsAtmel(id));
  CHECK(!jtagIdcodeIsAtmel(kBadId));

  // IR scan selects BYPASS (0xF): 1-bit register captures 0, then shifts
  // TDI through with one-bit delay.
  jtagIrScan(s, 0xF);
  CHECK_EQ((int)target.lastIr(), 0xF);
  uint32_t out = 0;
  jtagDrScan(s, 0xF, 4, &out);
  CHECK_EQ(out, 0xEu);

  // Reload IDCODE via IR=1 and read it again.
  jtagIrScan(s, 0x1);
  jtagDrScan(s, 0, 32, &out);
  CHECK_EQ(out, kClassicId);
  CHECK(target.tckRisingEdges() > 60);
  CHECK(!target.vccEverOutput());
  jtagPinsLeave();
  const uint8_t pins[] = {JTAG_PIN_TCK, JTAG_PIN_TMS, JTAG_PIN_TDI,
                          JTAG_PIN_TDO};
  for (uint8_t p : pins) CHECK(!xprogtest::pinDdrBit(p));
}

TEST_CASE(jtag_classic_enter_idcode_leave_and_bad_id) {
  Session s = fresh();
  FakeClassicJtagTarget target;
  target.setIdcode(kBadId);
  setModeJtag(s, 0x10);
  setVariant(s, 0x11, XPRG_JTAG_VARIANT_CLASSIC);
  target.attach();
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0x12, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, 0x12, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_FAILED);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK(!target.vccEverOutput());
  // Pins released after failed ENTER.
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TCK));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TMS));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TDI));

  FakeClassicJtagTarget good;
  Session s2 = fresh();
  setModeJtag(s2, 0x20);
  setVariant(s2, 0x21, XPRG_JTAG_VARIANT_CLASSIC);
  // Gating before ENTER: LEAVE/data commands fail with no pin activity.
  hosthal::clearEvents();
  out = testutil::send(s2, 0x22, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  xprogtest::expectXprog(out, 0x22, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_FAILED);
  out = testutil::send(s2, 0x23, {CMD_XPROG, XPRG_CMD_JTAG_GET_IDCODE});
  xprogtest::expectXprog(out, 0x23, XPRG_CMD_JTAG_GET_IDCODE, XPRG_ERR_FAILED);
  CHECK(!hasHardwareActivity());

  good.attach();
  out = testutil::send(s2, 0x24, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, 0x24, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s2.progMode, (int)STK_PROGMODE_JTAG);
  CHECK_EQ(s2.jtagIdcode, kClassicId);
  CHECK(good.progEnabled());
  CHECK(good.avrReset());
  CHECK_EQ(good.progEnableWrites(), 1);
  CHECK_EQ(good.resetWrites(), 1);
  CHECK(xprogtest::pinDdrBit(JTAG_PIN_TCK));
  CHECK(xprogtest::pinDdrBit(JTAG_PIN_TMS));
  CHECK(xprogtest::pinDdrBit(JTAG_PIN_TDI));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TDO));
  CHECK(!target.vccEverOutput());
  CHECK(!good.vccEverOutput());

  out = testutil::send(s2, 0x25, {CMD_XPROG, XPRG_CMD_JTAG_GET_IDCODE});
  xprogtest::expectXprog(out, 0x25, XPRG_CMD_JTAG_GET_IDCODE, XPRG_ERR_OK,
                         {0x09, 0x70, 0x20, 0x3F});
  out = testutil::send(s2, 0x26, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  xprogtest::expectXprog(out, 0x26, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s2.progMode, (int)STK_PROGMODE_NONE);
  CHECK(!good.progEnabled());
  CHECK(!good.avrReset());
  CHECK(!good.vccEverOutput());
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TCK));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TMS));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TDI));
}

TEST_CASE(jtag_classic_erase_flash_page_read_write_verify) {
  Session s = fresh();
  FakeClassicJtagTarget target;
  target.setFlash(0x10, 0x55);
  target.setFlash(0x1FF, 0xAA);
  setModeJtag(s, 0x30);
  setVariant(s, 0x31, XPRG_JTAG_VARIANT_CLASSIC);
  target.attach();
  std::vector<uint8_t> out =
      testutil::send(s, 0x32, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, 0x32, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);

  out = testutil::send(s, 0x33, eraseBody(XPRG_ERASE_CHIP, 0));
  xprogtest::expectXprog(out, 0x33, XPRG_CMD_ERASE, XPRG_ERR_OK);
  CHECK_EQ(target.chipEraseCount(), 1);
  CHECK_EQ((int)target.flash(0x10), 0xFF);
  CHECK_EQ((int)target.flash(0x1FF), 0xFF);
  CHECK_EQ((int)target.lock(), 0xFF);

  std::vector<uint8_t> page(256);
  for (int i = 0; i < 256; i++) page[i] = (uint8_t)(i ^ 0x5A);
  out = testutil::send(s, 0x34,
                       writeBody(XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
                                 0x0000, page));
  xprogtest::expectXprog(out, 0x34, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ(target.flashPageWriteCount(), 1);
  CHECK_EQ(target.pageLoadBytes() >= 256, true);
  for (int i = 0; i < 256; i++) CHECK_EQ((int)target.flash(i), (int)page[i]);

  std::vector<uint8_t> got =
      readMem(s, 0x35, XPRG_MEM_TYPE_APPL, 0x0000, 256);
  CHECK_BYTES_EQ(got, page);
  // Partial slice within a page (page read extracts requested range).
  got = readMem(s, 0x36, XPRG_MEM_TYPE_APPL, 0x0040, 16);
  std::vector<uint8_t> slice(page.begin() + 0x40, page.begin() + 0x50);
  CHECK_BYTES_EQ(got, slice);
  CHECK(target.pageReadBits() >= 256 * 8);

  // Non-default page size parameter (64 bytes) + unaligned write rejected.
  Session s2 = fresh();
  FakeClassicJtagTarget t2;
  t2.setPageSize(64);
  setModeJtag(s2, 0x40);
  setVariant(s2, 0x41, XPRG_JTAG_VARIANT_CLASSIC);
  setPageSizeParam(s2, 0x42, 64);
  t2.attach();
  out = testutil::send(s2, 0x43, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, 0x43, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  out = testutil::send(s2, 0x44, eraseBody(XPRG_ERASE_CHIP, 0));
  xprogtest::expectXprog(out, 0x44, XPRG_CMD_ERASE, XPRG_ERR_OK);
  std::vector<uint8_t> p64(64, 0x3C);
  out = testutil::send(s2, 0x45,
                       writeBody(XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
                                 0x40, p64));
  xprogtest::expectXprog(out, 0x45, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  got = readMem(s2, 0x46, XPRG_MEM_TYPE_APPL, 0x40, 64);
  CHECK_BYTES_EQ(got, p64);
  CHECK(!t2.vccEverOutput());
}

TEST_CASE(jtag_classic_eeprom_fuses_lock_signature_osccal) {
  Session s = fresh();
  FakeClassicJtagTarget target;
  setModeJtag(s, 0x50);
  setVariant(s, 0x51, XPRG_JTAG_VARIANT_CLASSIC);
  setPageSizeParam(s, 0x52, 32);
  target.attach();
  std::vector<uint8_t> out =
      testutil::send(s, 0x53, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, 0x53, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  out = testutil::send(s, 0x54, eraseBody(XPRG_ERASE_CHIP, 0));
  xprogtest::expectXprog(out, 0x54, XPRG_CMD_ERASE, XPRG_ERR_OK);

  // EEPROM: 12 bytes with a page-size-8 boundary split (pages 8).
  out = testutil::send(s, 0x55, param16Body(XPRG_PARAM_EEPPAGESIZE, 8));
  xprogtest::expectXprog(out, 0x55, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  std::vector<uint8_t> eedata = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
  out = testutil::send(s, 0x56,
                       writeBody(XPRG_MEM_TYPE_EEPROM, XPRG_WRITE_MODE_WRITE,
                                 0x10, eedata));
  xprogtest::expectXprog(out, 0x56, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ(target.eepromPageWriteCount(), 2);
  std::vector<uint8_t> got =
      readMem(s, 0x57, XPRG_MEM_TYPE_EEPROM, 0x10, 12);
  CHECK_BYTES_EQ(got, eedata);

  // Fuses: low=0, high=1, extended=2; write all three and read back.
  target.setFuse(0, 0xFF);
  target.setFuse(1, 0xFF);
  target.setFuse(2, 0xFF);
  out = testutil::send(s, 0x58,
                       writeBody(XPRG_MEM_TYPE_FUSE, 0x00, 0x00,
                                 {0xAA, 0xBB, 0xCC}));
  xprogtest::expectXprog(out, 0x58, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ(target.fuse(0), 0xAA);
  CHECK_EQ(target.fuse(1), 0xBB);
  CHECK_EQ(target.fuse(2), 0xCC);
  got = readMem(s, 0x59, XPRG_MEM_TYPE_FUSE, 0, 3);
  CHECK_BYTES_EQ(got, std::vector<uint8_t>({0xAA, 0xBB, 0xCC}));
  got = readMem(s, 0x5A, XPRG_MEM_TYPE_FUSE, 1, 1);
  CHECK_BYTES_EQ(got, std::vector<uint8_t>({0xBB}));

  // Lock bits (read/write).
  out = testutil::send(s, 0x5B,
                       writeBody(XPRG_MEM_TYPE_LOCKBITS, 0, 0, {0xFC}));
  xprogtest::expectXprog(out, 0x5B, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.lock(), 0x3C);
  got = readMem(s, 0x5C, XPRG_MEM_TYPE_LOCKBITS, 0, 1);
  CHECK_BYTES_EQ(got, std::vector<uint8_t>({0x3C}));

  // Signature bytes (FACTORY_CALIBRATION addresses 0..2) and OSCCAL 0x100.
  target.setSignature(0x1E, 0x97, 0x02);
  target.setOsccal(0xA5);
  got = readMem(s, 0x5D, XPRG_MEM_TYPE_FACTORY_CALIBRATION, 0, 3);
  CHECK_BYTES_EQ(got, std::vector<uint8_t>({0x1E, 0x97, 0x02}));
  got = readMem(s, 0x5E, XPRG_MEM_TYPE_FACTORY_CALIBRATION, 0x100, 1);
  CHECK_BYTES_EQ(got, std::vector<uint8_t>({0xA5}));
  // Factory calibration is read-only.
  hosthal::clearEvents();
  out = testutil::send(s, 0x5F,
                       writeBody(XPRG_MEM_TYPE_FACTORY_CALIBRATION, 2, 0,
                                 {0x00}));
  xprogtest::expectXprog(out, 0x5F, XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  CHECK(!hasHardwareActivity());
  CHECK(!target.vccEverOutput());
}

TEST_CASE(jtag_classic_validation_malformed_timeout_gating) {
  Session s = fresh();
  FakeClassicJtagTarget target;
  target.setBusyForever(true);
  setModeJtag(s, 0x60);
  setVariant(s, 0x61, XPRG_JTAG_VARIANT_CLASSIC);
  target.attach();
  hosthal::clearEvents();
  const std::vector<std::vector<uint8_t>> gated = {
      eraseBody(XPRG_ERASE_CHIP, 0),
      writeBody(XPRG_MEM_TYPE_APPL, 2, 0, {0x12}),
      readBody(XPRG_MEM_TYPE_APPL, 0, 1),
      {CMD_XPROG, XPRG_CMD_CRC, XPRG_CRC_APP},
      {CMD_XPROG, XPRG_CMD_JTAG_GET_IDCODE},
  };
  uint8_t seq = 0x62;
  for (const std::vector<uint8_t>& body : gated) {
    xprogtest::expectXprogNoActivity(s, seq++, body, body[1],
                                     XPRG_ERR_FAILED);
  }
  std::vector<uint8_t> out =
      testutil::send(s, 0x68, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, 0x68, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);

  hosthal::clearEvents();
  const std::vector<std::vector<uint8_t>> malformed = {
      {CMD_XPROG, XPRG_CMD_ERASE, XPRG_ERASE_CHIP, 0, 0, 0},
      eraseBody(XPRG_ERASE_APP, 0),
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_APPL, 2,
       0, 0, 0, 0, 0, 0},
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_APPL, 2,
       0, 0, 0, 0, 1, 1, 0},  // missing data byte
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_APPL, 2,
       0, 0, 0, 0, 1, 1, 0xFF},  // len 257
      writeBody(XPRG_MEM_TYPE_APPL, 0, 0, {0x11}),  // WRITE bit missing
      writeBody(XPRG_MEM_TYPE_APPL, 2, 1, {0x11}),  // unaligned page
      writeBody(XPRG_MEM_TYPE_FUSE, 0, 2, {0x11, 0x22}),  // out of range
      writeBody(XPRG_MEM_TYPE_LOCKBITS, 0, 0, {0x11, 0x22}),
      writeBody(XPRG_MEM_TYPE_USERSIG, 0, 0, {0x11}),
      {CMD_XPROG, XPRG_CMD_READ_MEM, XPRG_MEM_TYPE_APPL,
       0, 0, 0, 0, 1, 1},  // len 257
      readBody(XPRG_MEM_TYPE_FUSE, 3, 1),
      readBody(XPRG_MEM_TYPE_USERSIG, 0, 1),
      {CMD_XPROG, 0x7F, 0x00},
  };
  for (const std::vector<uint8_t>& body : malformed) {
    xprogtest::expectXprogNoActivity(s, seq++, body, body[1],
                                     XPRG_ERR_FAILED);
  }
  // Classic has no CRC command.
  xprogtest::expectXprogNoActivity(s, seq++,
                                   {CMD_XPROG, XPRG_CMD_CRC, XPRG_CRC_APP},
                                   XPRG_CMD_CRC, XPRG_ERR_FAILED);

  // Bounded timeout when the target never reports ready.
  std::vector<uint8_t> to =
      testutil::send(s, 0x80, eraseBody(XPRG_ERASE_CHIP, 0));
  xprogtest::expectXprog(to, 0x80, XPRG_CMD_ERASE, XPRG_ERR_TIMEOUT);
  CHECK(target.pollScans() > 0);
  // Leave still recovers and releases pins.
  out = testutil::send(s, 0x81, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  xprogtest::expectXprog(out, 0x81, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TCK));
  CHECK(!target.vccEverOutput());
}

TEST_CASE(jtag_chain_pagemode_halfus_params_validation) {
  Session s = fresh();
  hosthal::clearEvents();
  // Defaults from sessionInitDefaults.
  CHECK_EQ((int)s.xprogJtagChainLen, 1);
  CHECK_EQ((int)s.xprogJtagChainPos, 0);
  CHECK_EQ((int)s.xprogJtagPageMode, (int)XPRG_JTAG_PAGE_MODE_VIRTUAL);
  CHECK_EQ((int)s.xprogJtagHalfUs, 2);

  uint8_t seq = 0x10;
  std::vector<uint8_t> out =
      testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_CHAIN_LEN, 4));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogJtagChainLen, 4);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_CHAIN_POS, 3));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogJtagChainPos, 3);
  // New length must keep pos < len; len <= pos is rejected unchanged.
  const uint8_t badReduction[] = {1, 2, 3};
  for (uint8_t v : badReduction) {
    out = testutil::send(s, seq++,
                         param8Body(XPRG_PARAM_JTAG_CHAIN_LEN, v));
    xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                           XPRG_ERR_ILLEGAL_PARAM);
    CHECK_EQ((int)s.xprogJtagChainLen, 4);
    CHECK_EQ((int)s.xprogJtagChainPos, 3);
  }
  // Same length is accepted (len > pos); pos outside range rejected.
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_CHAIN_LEN, 4));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_CHAIN_POS, 4));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_ILLEGAL_PARAM);
  CHECK_EQ((int)s.xprogJtagChainPos, 3);

  // Out of range chain sizes.
  const uint8_t badLens[] = {0, 17, 0xFF};
  for (uint8_t v : badLens) {
    out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_CHAIN_LEN, v));
    xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                           XPRG_ERR_ILLEGAL_PARAM);
  }
  // Valid reduction once pos is moved down.
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_CHAIN_POS, 0));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_CHAIN_LEN, 1));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogJtagChainLen, 1);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_CHAIN_LEN, 16));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogJtagChainLen, 16);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_CHAIN_POS, 15));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogJtagChainPos, 15);

  // PAGE_MODE 1/2 valid, others illegal.
  out = testutil::send(s, seq++,
                       param8Body(XPRG_PARAM_JTAG_PAGE_MODE, 2));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogJtagPageMode, (int)XPRG_JTAG_PAGE_MODE_FDBR);
  const uint8_t badModes[] = {0, 3, 0xFF};
  for (uint8_t v : badModes) {
    out = testutil::send(s, seq++,
                         param8Body(XPRG_PARAM_JTAG_PAGE_MODE, v));
    xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                           XPRG_ERR_ILLEGAL_PARAM);
  }
  out = testutil::send(s, seq++,
                       param8Body(XPRG_PARAM_JTAG_PAGE_MODE, 1));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogJtagPageMode, 1);

  // HALF_US 1..50 valid, 0/>50 illegal.
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_HALF_US, 1));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogJtagHalfUs, 1);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_HALF_US, 50));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogJtagHalfUs, 50);
  const uint8_t badHalf[] = {0, 51, 0xFF};
  for (uint8_t v : badHalf) {
    out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_HALF_US, v));
    xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                           XPRG_ERR_ILLEGAL_PARAM);
  }
  CHECK_EQ((int)s.xprogJtagHalfUs, 50);

  // Malformed lengths (truncated or extra byte) -> FAILED for all 4 params.
  const uint8_t newParams[] = {
      XPRG_PARAM_JTAG_CHAIN_LEN, XPRG_PARAM_JTAG_CHAIN_POS,
      XPRG_PARAM_JTAG_PAGE_MODE, XPRG_PARAM_JTAG_HALF_US};
  for (uint8_t p : newParams) {
    xprogtest::expectXprogNoActivity(
        s, seq++, {CMD_XPROG, XPRG_CMD_SET_PARAM, p}, XPRG_CMD_SET_PARAM,
        XPRG_ERR_FAILED);
    xprogtest::expectXprogNoActivity(
        s, seq++, {CMD_XPROG, XPRG_CMD_SET_PARAM, p, 0x01, 0x02},
        XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
  }
  CHECK_EQ((int)s.xprogJtagChainLen, 16);
  CHECK_EQ((int)s.xprogJtagChainPos, 15);
  CHECK_EQ((int)s.xprogJtagPageMode, 1);
  CHECK_EQ((int)s.xprogJtagHalfUs, 50);
  CHECK(!hasHardwareActivity());
}

TEST_CASE(jtag_half_us_delay_timing) {
  Session s = fresh();
  FakeClassicJtagTarget target;
  target.attach();
  jtagPinsEnter();

  // Default 2 us half period: every TCK edge delay is 2 us (2 per clock).
  hosthal::clearEvents();
  jtagTapReset(s);
  CHECK(!hosthal::delayEvents().empty());
  for (const hosthal::DelayEvent& d : hosthal::delayEvents()) {
    CHECK_EQ(d.value, (uint32_t)2);
  }
  CHECK_EQ((int)hosthal::delayEvents().size(), 12);  // 6 clocks * 2 delays

  // Configured half-period is used by TAP reset/IR/DR scans.
  s.xprogJtagHalfUs = 7;
  hosthal::clearEvents();
  jtagTapReset(s);
  jtagIrScan(s, 0xF);
  uint32_t out = 0;
  jtagDrScan(s, 0x5A, 8, &out);
  CHECK(!hosthal::delayEvents().empty());
  for (const hosthal::DelayEvent& d : hosthal::delayEvents()) {
    CHECK_EQ(d.value, (uint32_t)7);
  }

  // Boundary value 1 us and 50 us reach the HAL.
  s.xprogJtagHalfUs = 1;
  hosthal::clearEvents();
  jtagTapReset(s);
  CHECK(!hosthal::delayEvents().empty());
  for (const hosthal::DelayEvent& d : hosthal::delayEvents()) {
    CHECK_EQ(d.value, (uint32_t)1);
  }
  s.xprogJtagHalfUs = 50;
  hosthal::clearEvents();
  jtagTapReset(s);
  CHECK(!hosthal::delayEvents().empty());
  for (const hosthal::DelayEvent& d : hosthal::delayEvents()) {
    CHECK_EQ(d.value, (uint32_t)50);
  }
  jtagPinsLeave();

  // End-to-end protocol SET_PARAM HALF_US affects ENTER TAP clocks.
  Session s2 = fresh();
  FakeClassicJtagTarget t2;
  setModeJtag(s2, 0x20);
  setVariant(s2, 0x21, XPRG_JTAG_VARIANT_CLASSIC);
  std::vector<uint8_t> resp =
      testutil::send(s2, 0x22,
                     param8Body(XPRG_PARAM_JTAG_HALF_US, 5));
  xprogtest::expectXprog(resp, 0x22, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  t2.attach();
  hosthal::clearEvents();
  resp = testutil::send(s2, 0x23, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(resp, 0x23, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK(!hosthal::delayEvents().empty());
  for (const hosthal::DelayEvent& d : hosthal::delayEvents()) {
    CHECK_EQ(d.value, (uint32_t)5);
  }
  CHECK(t2.progEnabled());
}

TEST_CASE(jtag_classic_fdbr_page_write_read_padding_ranges_timeout) {
  Session s = fresh();
  FakeClassicJtagTarget target;
  target.setFdbrMode(true);
  setModeJtag(s, 0x30);
  setVariant(s, 0x31, XPRG_JTAG_VARIANT_CLASSIC);
  std::vector<uint8_t> out =
      testutil::send(s, 0x32,
                     param8Body(XPRG_PARAM_JTAG_PAGE_MODE,
                                XPRG_JTAG_PAGE_MODE_FDBR));
  xprogtest::expectXprog(out, 0x32, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogJtagPageMode, (int)XPRG_JTAG_PAGE_MODE_FDBR);
  target.attach();
  out = testutil::send(s, 0x33, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, 0x33, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  out = testutil::send(s, 0x34, eraseBody(XPRG_ERASE_CHIP, 0));
  xprogtest::expectXprog(out, 0x34, XPRG_CMD_ERASE, XPRG_ERR_OK);

  // Full 256-byte FDBR page write: one 8-bit DR scan per byte, low/high
  // alternation driven by Update-DR, 13 TCK cycles between Update-DRs.
  std::vector<uint8_t> page(256);
  for (int i = 0; i < 256; i++) page[i] = (uint8_t)(i ^ 0xA5);
  target.setFuse(0, 0xFF);
  out = testutil::send(s, 0x35,
                       writeBody(XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
                                 0x0000, page));
  xprogtest::expectXprog(out, 0x35, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ(target.flashPageWriteCount(), 1);
  CHECK_EQ(target.pageLoadBytes(), 256);
  CHECK_EQ(target.fdbrLoadUpdates(), 256);
  CHECK_EQ(target.fdbrLowUpdates(), 128);
  CHECK_EQ(target.fdbrHighUpdates(), 128);
  CHECK_EQ(target.pageLoadBits(), 256 * 8);
  CHECK_EQ(target.fdbrBadWidthCount(), 0);
  // Each 8-bit DR scan gives 13 TCK cycles between Update-DR states, which
  // satisfies the FDBR page-load minimum of 11 TCK cycles.
  CHECK_EQ(target.fdbrMinUpdateGap(), 13);
  for (int i = 0; i < 256; i++) {
    CHECK_EQ((int)target.pageLoadByteAt((uint16_t)i), (int)page[i]);
    CHECK_EQ((int)target.flash(i), (int)page[i]);
  }

  // Full page FDBR read: Capture-DR captures byte immediately (no 8-bit
  // latency), low byte first then high.
  std::vector<uint8_t> got = readMem(s, 0x36, XPRG_MEM_TYPE_APPL, 0x0000,
                                     256);
  CHECK_BYTES_EQ(got, page);
  CHECK_EQ(target.fdbrCaptures(), 256);
  CHECK_EQ(target.fdbrReadUpdates(), 256);
  CHECK_EQ(target.pageReadBits(), 256 * 8);
  CHECK_EQ(target.fdbrBadWidthCount(), 0);

  // Odd start offset and unaligned length: host scans from the page base
  // through offset+len and extracts the requested slice.
  const int capBefore = target.fdbrCaptures();
  got = readMem(s, 0x37, XPRG_MEM_TYPE_APPL, 0x0041, 5);
  std::vector<uint8_t> slice(page.begin() + 0x41, page.begin() + 0x46);
  CHECK_BYTES_EQ(got, slice);
  CHECK_EQ(target.fdbrCaptures() - capBefore, 0x41 + 5);
  // Another odd start/length near the end of the page.
  got = readMem(s, 0x38, XPRG_MEM_TYPE_APPL, 0x0081, 3);
  std::vector<uint8_t> slice2(page.begin() + 0x81, page.begin() + 0x84);
  CHECK_BYTES_EQ(got, slice2);
  got = readMem(s, 0x39, XPRG_MEM_TYPE_APPL, 0x00FF, 1);
  CHECK_BYTES_EQ(got, std::vector<uint8_t>({page[0xFF]}));

  // Short aligned write is padded to the full page with 0xFF.
  std::vector<uint8_t> shortPage = {0x11, 0x22, 0x33, 0x44, 0x55};
  const int loadBytesBefore = target.pageLoadBytes();
  const int lowBefore = target.fdbrLowUpdates();
  out = testutil::send(s, 0x3A,
                       writeBody(XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
                                 0x0100, shortPage));
  xprogtest::expectXprog(out, 0x3A, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ(target.pageLoadBytes() - loadBytesBefore, 256);
  CHECK_EQ(target.fdbrLowUpdates() - lowBefore, 128);
  for (int i = 0; i < 256; i++) {
    const uint8_t expected = i < 5 ? shortPage[i] : 0xFF;
    CHECK_EQ((int)target.pageLoadByteAt((uint16_t)i), (int)expected);
    CHECK_EQ((int)target.flash(0x100 + i), (int)expected);
  }
  got = readMem(s, 0x3B, XPRG_MEM_TYPE_APPL, 0x0101, 3);
  CHECK_BYTES_EQ(got, std::vector<uint8_t>({0x22, 0x33, 0x44}));

  // Range/alignment rules are unchanged in FDBR mode and reject before
  // any pin activity.
  hosthal::clearEvents();
  out = testutil::send(s, 0x3C,
                       readBody(XPRG_MEM_TYPE_APPL, 0x00FF, 2));
  xprogtest::expectXprog(out, 0x3C, XPRG_CMD_READ_MEM,
                         XPRG_ERR_FAILED);
  CHECK(!hasHardwareActivity());
  hosthal::clearEvents();
  out = testutil::send(s, 0x3D,
                       writeBody(XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
                                 0x0041, {0x12}));
  xprogtest::expectXprog(out, 0x3D, XPRG_CMD_WRITE_MEM,
                         XPRG_ERR_FAILED);
  CHECK(!hasHardwareActivity());
  hosthal::clearEvents();
  out = testutil::send(s, 0x3E, readBody(XPRG_MEM_TYPE_APPL, 0, 0));
  xprogtest::expectXprog(out, 0x3E, XPRG_CMD_READ_MEM, XPRG_ERR_OK);
  CHECK(!hasHardwareActivity());
  out = testutil::send(s, 0x3F, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  xprogtest::expectXprog(out, 0x3F, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK(!target.vccEverOutput());

  // Non-default page size 64 in FDBR mode.
  Session s2 = fresh();
  FakeClassicJtagTarget t2;
  t2.setFdbrMode(true);
  t2.setPageSize(64);
  setModeJtag(s2, 0x40);
  setVariant(s2, 0x41, XPRG_JTAG_VARIANT_CLASSIC);
  setPageSizeParam(s2, 0x42, 64);
  out = testutil::send(s2, 0x43,
                       param8Body(XPRG_PARAM_JTAG_PAGE_MODE,
                                  XPRG_JTAG_PAGE_MODE_FDBR));
  xprogtest::expectXprog(out, 0x43, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  t2.attach();
  out = testutil::send(s2, 0x44, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, 0x44, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  out = testutil::send(s2, 0x45, eraseBody(XPRG_ERASE_CHIP, 0));
  xprogtest::expectXprog(out, 0x45, XPRG_CMD_ERASE, XPRG_ERR_OK);
  std::vector<uint8_t> p64(64);
  for (int i = 0; i < 64; i++) p64[i] = (uint8_t)(0x80 + i);
  out = testutil::send(s2, 0x46,
                       writeBody(XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
                                 0x0040, p64));
  xprogtest::expectXprog(out, 0x46, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ(t2.pageLoadBytes(), 64);
  CHECK_EQ(t2.fdbrLowUpdates(), 32);
  CHECK_EQ(t2.fdbrHighUpdates(), 32);
  CHECK_EQ(t2.fdbrBadWidthCount(), 0);
  got = readMem(s2, 0x47, XPRG_MEM_TYPE_APPL, 0x0045, 3);
  CHECK_BYTES_EQ(got, std::vector<uint8_t>({p64[5], p64[6], p64[7]}));
  // Request crossing the 64-byte page boundary is rejected.
  out = testutil::send(s2, 0x48, readBody(XPRG_MEM_TYPE_APPL, 0x007E, 3));
  xprogtest::expectXprog(out, 0x48, XPRG_CMD_READ_MEM,
                         XPRG_ERR_FAILED);
  out = testutil::send(s2, 0x49, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  xprogtest::expectXprog(out, 0x49, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK(!t2.vccEverOutput());

  // FDBR page write busy poll timeout is bounded and LEAVE recovers.
  Session s3 = fresh();
  FakeClassicJtagTarget t3;
  t3.setFdbrMode(true);
  t3.setPageSize(16);
  t3.setBusyForever(true);
  setModeJtag(s3, 0x50);
  setVariant(s3, 0x51, XPRG_JTAG_VARIANT_CLASSIC);
  setPageSizeParam(s3, 0x52, 16);
  out = testutil::send(s3, 0x53,
                       param8Body(XPRG_PARAM_JTAG_PAGE_MODE,
                                  XPRG_JTAG_PAGE_MODE_FDBR));
  xprogtest::expectXprog(out, 0x53, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  t3.attach();
  out = testutil::send(s3, 0x54, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, 0x54, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  out = testutil::send(s3, 0x55,
                       writeBody(XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
                                 0x0000, std::vector<uint8_t>(16, 0x00)));
  xprogtest::expectXprog(out, 0x55, XPRG_CMD_WRITE_MEM, XPRG_ERR_TIMEOUT);
  CHECK(t3.pollScans() > 0);
  CHECK_EQ(t3.fdbrLoadUpdates(), 16);
  out = testutil::send(s3, 0x56, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  xprogtest::expectXprog(out, 0x56, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TCK));
  CHECK(!t3.vccEverOutput());
}
