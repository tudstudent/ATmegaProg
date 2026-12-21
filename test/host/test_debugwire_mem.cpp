/*
  test_debugwire_mem.cpp
  debugWIRE memory/programming engine tests with FakeDebugWireTarget:
  signature/ID (0xF3), CPU registers, SRAM, flash page erase/write/read via
  SPM/LPM/DWDR, EEPROM read/write, unsupported fuses/lock/erase, bounds and
  parameter validation, bit corruption, and cleanup after LEAVE.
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
#include "debugwire_test_utils.h"

using namespace xprogtest;
using namespace dwtest;
using cmdtest::fresh;

namespace {

void enterConfigured(Session& s, FakeDebugWireTarget& target,
                     uint16_t flashPage = 16, uint8_t seq = 0x10) {
  setModeDebugWire(s, seq);
  uint8_t q = (uint8_t)(seq + 1);
  configureDw(s, q, flashPage, 0x3F00);
  target.setFlashPageSize(flashPage);
  target.attach();
  std::vector<uint8_t> out =
      testutil::send(s, q++, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, (uint8_t)(q - 1), XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
}

std::vector<uint8_t> byteSeq(uint8_t start, uint8_t n) {
  std::vector<uint8_t> v;
  for (uint8_t i = 0; i < n; i++) v.push_back((uint8_t)(start + i));
  return v;
}

}  // namespace

TEST_CASE(debugwire_read_id_and_corruption) {
  Session s = fresh();
  FakeDebugWireTarget target;
  target.setSignature(0x1E, 0x95, 0x0F);
  hosthal::clearEvents();
  enterConfigured(s, target, 16, 0x10);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_DEBUGWIRE);

  // Full 3-byte signature and slices.
  std::vector<uint8_t> out =
      testutil::send(s, 0x30, readBody(XPRG_MEM_TYPE_DEBUGWIRE_ID, 0, 3));
  expectXprog(out, 0x30, XPRG_CMD_READ_MEM, XPRG_ERR_OK,
              {0x1E, 0x95, 0x0F});
  out = testutil::send(s, 0x31,
                       readBody(XPRG_MEM_TYPE_DEBUGWIRE_ID, 1, 2));
  expectXprog(out, 0x31, XPRG_CMD_READ_MEM, XPRG_ERR_OK, {0x95, 0x0F});
  out = testutil::send(s, 0x32,
                       readBody(XPRG_MEM_TYPE_DEBUGWIRE_ID, 2, 1));
  expectXprog(out, 0x32, XPRG_CMD_READ_MEM, XPRG_ERR_OK, {0x0F});
  // Zero length is a no-op success with empty data.
  out = testutil::send(s, 0x33,
                       readBody(XPRG_MEM_TYPE_DEBUGWIRE_ID, 0, 0));
  expectXprog(out, 0x33, XPRG_CMD_READ_MEM, XPRG_ERR_OK, {});

  // Out-of-range ID slices and ID writes are rejected before wire activity.
  const std::vector<std::vector<uint8_t> > bad = {
      readBody(XPRG_MEM_TYPE_DEBUGWIRE_ID, 3, 1),
      readBody(XPRG_MEM_TYPE_DEBUGWIRE_ID, 2, 2),
      writeBody(XPRG_MEM_TYPE_DEBUGWIRE_ID, 0, 0, {0x1E, 0x95, 0x0F}),
  };
  uint8_t seq = 0x34;
  for (const std::vector<uint8_t>& body : bad) {
    hosthal::clearEvents();
    out = testutil::send(s, seq++, body);
    expectXprog(out, (uint8_t)(seq - 1), body[1], XPRG_ERR_FAILED);
    CHECK(!cmdtest::hasHardwareActivity());
  }

  // A corrupted response data bit is not detectable by the 8N1 link itself
  // (no parity/CRC in debugWIRE); it propagates to the returned signature.
  target.corruptNextBit();
  out = testutil::send(s, 0x40, readBody(XPRG_MEM_TYPE_DEBUGWIRE_ID, 0, 3));
  expectXprog(out, 0x40, XPRG_CMD_READ_MEM, XPRG_ERR_OK,
              {0x1E, 0x95, 0x0B});
  CHECK(!target.hostDroveHighOnDw());
  CHECK(!target.vccEverDriven());
}

TEST_CASE(debugwire_cpu_registers_and_sram) {
  Session s = fresh();
  FakeDebugWireTarget target;
  enterConfigured(s, target, 16, 0x10);

  // CPU register write/read (r4..r7).
  const std::vector<uint8_t> regs = {0xA1, 0xB2, 0xC3, 0xD4};
  std::vector<uint8_t> out =
      testutil::send(s, 0x30,
                     writeBody(XPRG_MEM_TYPE_DEBUGWIRE_REGS, 0, 4, regs));
  expectXprog(out, 0x30, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  for (uint8_t i = 0; i < 4; i++) CHECK_EQ((int)target.reg(4 + i), (int)regs[i]);
  out = testutil::send(s, 0x31,
                       readBody(XPRG_MEM_TYPE_DEBUGWIRE_REGS, 4, 4));
  expectXprog(out, 0x31, XPRG_CMD_READ_MEM, XPRG_ERR_OK, regs);

  // Register bounds: addr/len beyond r0..r31 rejected without wire activity.
  const std::vector<std::vector<uint8_t> > badRegs = {
      readBody(XPRG_MEM_TYPE_DEBUGWIRE_REGS, 32, 1),
      readBody(XPRG_MEM_TYPE_DEBUGWIRE_REGS, 30, 3),
      writeBody(XPRG_MEM_TYPE_DEBUGWIRE_REGS, 0, 0, {}),
      writeBody(XPRG_MEM_TYPE_DEBUGWIRE_REGS, 0, 32, {0xAA}),
      writeBody(XPRG_MEM_TYPE_DEBUGWIRE_REGS, 0, 31, {0xAA, 0xBB}),
  };
  uint8_t seq = 0x32;
  for (const std::vector<uint8_t>& body : badRegs) {
    hosthal::clearEvents();
    out = testutil::send(s, seq++, body);
    expectXprog(out, (uint8_t)(seq - 1), body[1], XPRG_ERR_FAILED);
    CHECK(!cmdtest::hasHardwareActivity());
  }

  // SRAM write/read (data space address 0x0100..0x0107).
  const std::vector<uint8_t> sram = {0x10, 0x21, 0x32, 0x43,
                                     0x54, 0x65, 0x76, 0x87};
  out = testutil::send(
      s, 0x40, writeBody(XPRG_MEM_TYPE_DATA, 0, 0x0100, sram));
  expectXprog(out, 0x40, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  for (uint16_t i = 0; i < sram.size(); i++) {
    CHECK_EQ((int)target.sram((uint16_t)(0x0100 + i)), (int)sram[i]);
  }
  out = testutil::send(s, 0x41,
                       readBody(XPRG_MEM_TYPE_DATA, 0x0100, 8));
  expectXprog(out, 0x41, XPRG_CMD_READ_MEM, XPRG_ERR_OK, sram);

  // SRAM bounds and zero-length write rejection.
  hosthal::clearEvents();
  out = testutil::send(s, 0x42, readBody(XPRG_MEM_TYPE_DATA, 0xFFFF, 2));
  expectXprog(out, 0x42, XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
  CHECK(!cmdtest::hasHardwareActivity());
  out = testutil::send(s, 0x43, readBody(XPRG_MEM_TYPE_DATA, 0x10000, 1));
  expectXprog(out, 0x43, XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
  CHECK(!cmdtest::hasHardwareActivity());
  out = testutil::send(s, 0x44, readBody(XPRG_MEM_TYPE_DATA, 0x0100, 0));
  expectXprog(out, 0x44, XPRG_CMD_READ_MEM, XPRG_ERR_OK, {});
  out = testutil::send(s, 0x45, writeBody(XPRG_MEM_TYPE_DATA, 0, 0x100, {}));
  expectXprog(out, 0x45, XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
}

TEST_CASE(debugwire_flash_page_and_readback) {
  Session s = fresh();
  FakeDebugWireTarget target;
  enterConfigured(s, target, 16, 0x10);
  const std::vector<uint8_t> page = byteSeq(0x00, 16);
  target.setFlash(0x0040, std::vector<uint8_t>(16, 0xFF));

  std::vector<uint8_t> out = testutil::send(
      s, 0x30, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0040, page));
  expectXprog(out, 0x30, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK(target.flashPageEraseCount() >= 1);
  CHECK(target.flashPageWriteCount() >= 1);
  CHECK(target.spmCount() > 0);
  for (uint32_t i = 0; i < page.size(); i++) {
    CHECK_EQ((int)target.flash(0x0040 + i), (int)page[i]);
  }

  out = testutil::send(s, 0x31, readBody(XPRG_MEM_TYPE_APPL, 0x0040, 16));
  expectXprog(out, 0x31, XPRG_CMD_READ_MEM, XPRG_ERR_OK, page);
  out = testutil::send(s, 0x32, readBody(XPRG_MEM_TYPE_BOOT, 0x0044, 4));
  expectXprog(out, 0x32, XPRG_CMD_READ_MEM, XPRG_ERR_OK, {0x04, 0x05, 0x06, 0x07});

  // Boot memory type writes the same flash array.
  const std::vector<uint8_t> page2 = byteSeq(0x80, 16);
  out = testutil::send(s, 0x33,
                       writeBody(XPRG_MEM_TYPE_BOOT, 0, 0x0080, page2));
  expectXprog(out, 0x33, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  out = testutil::send(s, 0x34, readBody(XPRG_MEM_TYPE_BOOT, 0x0080, 16));
  expectXprog(out, 0x34, XPRG_CMD_READ_MEM, XPRG_ERR_OK, page2);

  // Page-size/cross-page/range validation with no wire activity. (Partial
  // in-page writes are valid read-modify-write; see
  // test_debugwire_partial_page.cpp. >64 KiB needs DW_RAMPZ_ADDR; see
  // test_debugwire_over64k.cpp.)
  const std::vector<std::vector<uint8_t> > bad = {
      writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0041, page),       // crosses page
      writeBody(XPRG_MEM_TYPE_APPL, 0, 0x10000, page),      // >64K, no RAMPZ
      writeBody(XPRG_MEM_TYPE_APPL, 0, 0xFFF8, page),       // crosses page
      readBody(XPRG_MEM_TYPE_APPL, 0xFFFF, 2),              // >64K, no RAMPZ
      readBody(XPRG_MEM_TYPE_APPL, 0x10000, 1),             // >64K, no RAMPZ
  };
  uint8_t seq = 0x40;
  for (const std::vector<uint8_t>& body : bad) {
    hosthal::clearEvents();
    out = testutil::send(s, seq++, body);
    expectXprog(out, (uint8_t)(seq - 1), body[1], XPRG_ERR_FAILED);
    CHECK(!cmdtest::hasHardwareActivity());
  }
  CHECK(!target.hostDroveHighOnDw());
  CHECK(!target.vccEverDriven());

  // LEAVE releases pins and disables debugWIRE.
  out = testutil::send(s, 0x60, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  expectXprog(out, 0x60, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK(target.lastDisableSent());
  CHECK(dwPinReleased());
}

TEST_CASE(debugwire_eeprom_and_unconfigured_params) {
  Session s = fresh();
  FakeDebugWireTarget target;
  enterConfigured(s, target, 16, 0x10);
  const std::vector<uint8_t> ee = {0x11, 0x22, 0x33, 0x44};
  std::vector<uint8_t> out = testutil::send(
      s, 0x30, writeBody(XPRG_MEM_TYPE_EEPROM, 0, 0x0010, ee));
  expectXprog(out, 0x30, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ(target.eepromWriteCount(), 4);
  CHECK_EQ(target.eepromMissingEempeCount(), 0);
  for (uint16_t i = 0; i < ee.size(); i++) {
    CHECK_EQ((int)target.eeprom((uint16_t)(0x0010 + i)), (int)ee[i]);
  }
  out = testutil::send(s, 0x31, readBody(XPRG_MEM_TYPE_EEPROM, 0x0010, 4));
  expectXprog(out, 0x31, XPRG_CMD_READ_MEM, XPRG_ERR_OK, ee);
  out = testutil::send(s, 0x32, readBody(XPRG_MEM_TYPE_EEPROM, 0x0020, 2));
  expectXprog(out, 0x32, XPRG_CMD_READ_MEM, XPRG_ERR_OK, {0xFF, 0xFF});

  // Unsupported memories: fuses/lockbits/usersig/erase/CRC fail without
  // touching pins (lockbits/fuses are an ISP/parallel-programming property).
  hosthal::clearEvents();
  const std::vector<std::vector<uint8_t> > unsupported = {
      writeBody(XPRG_MEM_TYPE_FUSE, 0, 0, {0x00}),
      writeBody(XPRG_MEM_TYPE_LOCKBITS, 0, 0, {0x00}),
      writeBody(XPRG_MEM_TYPE_USERSIG, 0, 0, {0x00}),
      writeBody(XPRG_MEM_TYPE_FACTORY_CALIBRATION, 0, 0, {0x00}),
      readBody(XPRG_MEM_TYPE_FUSE, 0, 1),
      readBody(XPRG_MEM_TYPE_FACTORY_CALIBRATION, 0, 1),
      eraseBody(XPRG_ERASE_CHIP, 0),
      eraseBody(XPRG_ERASE_APP, 0),
      eraseBody(XPRG_ERASE_EEPROM, 0),
      {CMD_XPROG, XPRG_CMD_CRC, XPRG_CRC_APP},
  };
  uint8_t seq = 0x40;
  for (const std::vector<uint8_t>& body : unsupported) {
    out = testutil::send(s, seq++, body);
    expectXprog(out, (uint8_t)(seq - 1), body[1], XPRG_ERR_FAILED);
  }
  CHECK(!cmdtest::hasHardwareActivity());

  // Clearing the EEPROM register parameters rejects EEPROM access cleanly.
  out = testutil::send(
      s, 0x50, param4Body(XPRG_PARAM_DW_EEPROM_REGS, 0, 0, 0, 0));
  expectXprog(out, 0x50, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  hosthal::clearEvents();
  out = testutil::send(s, 0x51, readBody(XPRG_MEM_TYPE_EEPROM, 0x0010, 1));
  expectXprog(out, 0x51, XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
  CHECK(!cmdtest::hasHardwareActivity());
}
