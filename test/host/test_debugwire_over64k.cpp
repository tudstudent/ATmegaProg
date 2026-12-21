/*
  test_debugwire_over64k.cpp
  debugWIRE >64 KiB classic-AVR flash support with DW_RAMPZ_ADDR (0x14):
  parameter defaults/exact-length/range validation, RAMPZ/ELPM reads at high
  addresses and across 64 KiB boundaries, rejections without RAMPZ, 24-bit
  address bounds, RAMPZ/SPM 24-bit page erase/program/write, low-page RAMPZ
  reload, and full 16-bit DW_SPM_PC on the wire.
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

const uint8_t kRampzIo = 0x3B;  // classic ATmega128/ATmega2560 RAMPZ I/O address

void enterConfigured(Session& s, FakeDebugWireTarget& target,
                     uint16_t flashPage, uint8_t rampzAddr, uint8_t seq) {
  setModeDebugWire(s, seq);
  uint8_t q = (uint8_t)(seq + 1);
  configureDw(s, q, flashPage, 0x3F00, rampzAddr);
  target.setFlashPageSize(flashPage);
  if (rampzAddr != 0) target.setRampzAddr(rampzAddr);
  target.attach();
  std::vector<uint8_t> out =
      testutil::send(s, q++, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, (uint8_t)(q - 1), XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
}

std::vector<uint8_t> byteSeq(uint8_t start, uint16_t n) {
  std::vector<uint8_t> v;
  for (uint16_t i = 0; i < n; i++) v.push_back((uint8_t)(start + i));
  return v;
}

}  // namespace

TEST_CASE(debugwire_rampz_param_defaults_and_validation) {
  Session s = fresh();
  CHECK_EQ((int)s.dwRampzAddr, 0);
  hosthal::clearEvents();
  uint8_t seq = 0x10;

  // 1..0x3F are valid I/O addresses and stored.
  std::vector<uint8_t> out =
      testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_RAMPZ_ADDR, kRampzIo));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.dwRampzAddr, kRampzIo);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_RAMPZ_ADDR, 0x01));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.dwRampzAddr, 0x01);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_RAMPZ_ADDR, 0x3F));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.dwRampzAddr, 0x3F);

  // >0x3F rejected with ILLEGAL_PARAM without mutation.
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_RAMPZ_ADDR, 0x40));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
              XPRG_ERR_ILLEGAL_PARAM);
  CHECK_EQ((int)s.dwRampzAddr, 0x3F);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_RAMPZ_ADDR, 0xFF));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
              XPRG_ERR_ILLEGAL_PARAM);
  CHECK_EQ((int)s.dwRampzAddr, 0x3F);

  // Exact body length 4: missing value and extra trailing byte -> FAILED.
  out = testutil::send(
      s, seq++, {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_DW_RAMPZ_ADDR});
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
  CHECK_EQ((int)s.dwRampzAddr, 0x3F);
  out = testutil::send(
      s, seq++,
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_DW_RAMPZ_ADDR, 0x3A, 0x00});
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
  CHECK_EQ((int)s.dwRampzAddr, 0x3F);

  // 0 clears/disables RAMPZ again (64 KiB-only mode).
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_RAMPZ_ADDR, 0));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.dwRampzAddr, 0);
  CHECK(!cmdtest::hasHardwareActivity());
}

TEST_CASE(debugwire_over64k_flash_read_and_rampz_gating) {
  // Without RAMPZ configured any flash range touching >0xFFFF fails before
  // any pin/wire activity (both full-page and partial writes, APPL/BOOT).
  {
    Session s = fresh();
    FakeDebugWireTarget target;
    enterConfigured(s, target, 16, 0, 0x10);
    target.setFlash(0x10000, {0x11, 0x22});
    const std::vector<std::vector<uint8_t> > bad = {
        readBody(XPRG_MEM_TYPE_APPL, 0x10000, 1),
        readBody(XPRG_MEM_TYPE_APPL, 0xFFFF, 2),
        readBody(XPRG_MEM_TYPE_BOOT, 0x10000, 2),
        writeBody(XPRG_MEM_TYPE_APPL, 0, 0x10000,
                  std::vector<uint8_t>(16, 0x33)),
        writeBody(XPRG_MEM_TYPE_APPL, 0, 0x10000, {0x33}),
    };
    uint8_t seq = 0x30;
    for (const std::vector<uint8_t>& body : bad) {
      expectXprogNoActivity(s, seq++, body, body[1], XPRG_ERR_FAILED);
    }
    CHECK_EQ((int)target.flash(0x10000), 0x11);
    CHECK_EQ((int)target.flash(0x10001), 0x22);
  }

  // With RAMPZ configured: ELPM reads at high addresses, across 0x10000 and
  // 0x20000 boundaries, and at the 24-bit upper bound.
  {
    Session s = fresh();
    FakeDebugWireTarget target;
    enterConfigured(s, target, 16, kRampzIo, 0x10);
    CHECK_EQ((int)s.dwRampzAddr, kRampzIo);

    const std::vector<uint8_t> high = byteSeq(0x40, 16);
    const std::vector<uint8_t> cross1 = byteSeq(0x80, 32);
    const std::vector<uint8_t> cross2 = byteSeq(0xA0, 16);
    const std::vector<uint8_t> low = byteSeq(0x10, 4);
    target.setFlash(0x20100, high);
    target.setFlash(0xFFF0, cross1);
    target.setFlash(0x1FFF8, cross2);
    target.setFlash(0x0040, low);
    target.setFlash(0xFFFFFF, {0x5A});

    uint8_t seq = 0x30;
    int elpm0 = target.elpmCount();
    int lpm0 = target.lpmCount();
    int rw0 = target.rampzWriteCount();
    std::vector<uint8_t> out = testutil::send(
        s, seq++, readBody(XPRG_MEM_TYPE_APPL, 0x20100, 16));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_READ_MEM, XPRG_ERR_OK, high);
    CHECK_EQ(target.elpmCount() - elpm0, 16);
    CHECK_EQ(target.lpmCount() - lpm0, 0);
    CHECK(target.rampzWriteCount() >= rw0 + 1);
    CHECK_EQ((int)target.rampz(), 2);

    // BOOT maps the same 24-bit flash array.
    elpm0 = target.elpmCount();
    out = testutil::send(s, seq++,
                         readBody(XPRG_MEM_TYPE_BOOT, 0x20104, 4));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_READ_MEM, XPRG_ERR_OK,
                std::vector<uint8_t>(high.begin() + 4, high.begin() + 8));
    CHECK_EQ(target.elpmCount() - elpm0, 4);

    // Crossing 0x10000: two chunks, RAMPZ reloaded at the 64 KiB boundary.
    elpm0 = target.elpmCount();
    lpm0 = target.lpmCount();
    rw0 = target.rampzWriteCount();
    out = testutil::send(s, seq++,
                         readBody(XPRG_MEM_TYPE_APPL, 0xFFF0, 32));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_READ_MEM, XPRG_ERR_OK,
                cross1);
    CHECK_EQ(target.elpmCount() - elpm0, 32);
    CHECK_EQ(target.lpmCount() - lpm0, 0);
    CHECK(target.rampzWriteCount() >= rw0 + 2);
    CHECK_EQ((int)target.rampz(), 1);

    // Crossing 0x20000 from below.
    elpm0 = target.elpmCount();
    lpm0 = target.lpmCount();
    rw0 = target.rampzWriteCount();
    out = testutil::send(s, seq++,
                         readBody(XPRG_MEM_TYPE_APPL, 0x1FFF8, 16));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_READ_MEM, XPRG_ERR_OK,
                cross2);
    CHECK_EQ(target.elpmCount() - elpm0, 16);
    CHECK_EQ(target.lpmCount() - lpm0, 0);
    CHECK(target.rampzWriteCount() >= rw0 + 2);
    CHECK_EQ((int)target.rampz(), 2);

    // Low-only reads still use LPM even when RAMPZ is configured.
    lpm0 = target.lpmCount();
    elpm0 = target.elpmCount();
    out = testutil::send(s, seq++, readBody(XPRG_MEM_TYPE_APPL, 0x0040, 4));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_READ_MEM, XPRG_ERR_OK, low);
    CHECK_EQ(target.lpmCount() - lpm0, 4);
    CHECK_EQ(target.elpmCount() - elpm0, 0);

    // 24-bit upper boundary (0xFFFFFF) is readable; out-of-range rejects
    // before any wire activity. DATA and EEPROM stay 16-bit.
    out = testutil::send(s, seq++,
                         readBody(XPRG_MEM_TYPE_APPL, 0xFFFFFF, 1));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_READ_MEM, XPRG_ERR_OK,
                {0x5A});
    CHECK_EQ((int)target.rampz(), 0xFF);
    expectXprogNoActivity(s, seq++,
                          readBody(XPRG_MEM_TYPE_APPL, 0xFFFFFF, 2),
                          XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
    expectXprogNoActivity(s, seq++,
                          readBody(XPRG_MEM_TYPE_APPL, 0x1000000, 1),
                          XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
    expectXprogNoActivity(s, seq++,
                          readBody(XPRG_MEM_TYPE_DATA, 0x10000, 1),
                          XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
    expectXprogNoActivity(s, seq++,
                          readBody(XPRG_MEM_TYPE_EEPROM, 0x10000, 1),
                          XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
    expectXprogNoActivity(s, seq++,
                          writeBody(XPRG_MEM_TYPE_DATA, 0, 0x10000, {0x01}),
                          XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  }
}

TEST_CASE(debugwire_over64k_flash_page_write) {
  Session s = fresh();
  FakeDebugWireTarget target;
  enterConfigured(s, target, 16, kRampzIo, 0x10);

  // Full 16-bit SPM word PC is sent on D0 (0xFFFF is a valid boot-section PC).
  uint8_t seq = 0x30;
  std::vector<uint8_t> out = testutil::send(
      s, seq++, param16Body(XPRG_PARAM_DW_SPM_PC, 0xFFFF));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.dwSpmPc, 0xFFFF);

  // High page 0x20040 with neighboring pages marked.
  target.setFlash(0x20030, std::vector<uint8_t>(0x40, 0xEE));
  const std::vector<uint8_t> highPage = byteSeq(0x40, 16);
  const int erase0 = target.flashPageEraseCount();
  const int write0 = target.flashPageWriteCount();
  const int spm0 = target.spmCount();
  const int lpm0 = target.lpmCount();
  const int elpm0 = target.elpmCount();
  const int rw0 = target.rampzWriteCount();
  // The first debugWIRE command of the page write is the D0 PC load with the
  // full 16-bit value 0xFFFF (0xD0, high, low on the wire).
  const int rxBefore = target.rxByteCount();
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x20040, highPage));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK(target.rxByteCount() >= rxBefore + 3);
  CHECK_EQ((int)target.received()[rxBefore], 0xD0);
  CHECK_EQ((int)target.received()[rxBefore + 1], 0xFF);
  CHECK_EQ((int)target.received()[rxBefore + 2], 0xFF);
  CHECK_EQ(target.flashPageEraseCount() - erase0, 1);
  CHECK_EQ(target.flashPageWriteCount() - write0, 1);
  CHECK(target.spmCount() > spm0);
  // Full aligned page write skips the readback.
  CHECK_EQ(target.lpmCount(), lpm0);
  CHECK_EQ(target.elpmCount(), elpm0);
  CHECK(target.rampzWriteCount() >= rw0 + 3);
  CHECK_EQ((int)target.rampz(), 2);
  CHECK_EQ(target.lastSpmAddr(), (uint32_t)0x20040);
  for (uint32_t i = 0; i < 16; i++) {
    CHECK_EQ((int)target.flash(0x20040 + i), (int)highPage[i]);
  }
  for (uint32_t i = 0; i < 16; i++) {
    CHECK_EQ((int)target.flash(0x20030 + i), 0xEE);
    CHECK_EQ((int)target.flash(0x20050 + i), 0xEE);
  }

  // BOOT page write at 0x10000 (first page above 64 KiB); neighbors marked.
  target.setFlash(0xFFE0, std::vector<uint8_t>(0x40, 0xDD));
  const std::vector<uint8_t> boundaryPage = byteSeq(0x60, 16);
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_BOOT, 0, 0x10000, boundaryPage));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.rampz(), 1);
  CHECK_EQ(target.lastSpmAddr(), (uint32_t)0x10000);
  for (uint32_t i = 0; i < 16; i++) {
    CHECK_EQ((int)target.flash(0x10000 + i), (int)boundaryPage[i]);
  }
  for (uint32_t i = 0; i < 16; i++) {
    CHECK_EQ((int)target.flash(0xFFF0 + i), 0xDD);
    CHECK_EQ((int)target.flash(0x10010 + i), 0xDD);
  }

  // Low page write after a high-page write must explicitly restore RAMPZ=0
  // so the target does not program the high alias of the low page.
  target.setFlash(0x0040, std::vector<uint8_t>(16, 0xCC));
  const std::vector<uint8_t> lowPage = byteSeq(0x80, 16);
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0040, lowPage));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.rampz(), 0);
  CHECK_EQ(target.lastSpmAddr(), (uint32_t)0x0040);
  for (uint32_t i = 0; i < 16; i++) {
    CHECK_EQ((int)target.flash(0x0040 + i), (int)lowPage[i]);
    CHECK_EQ((int)target.flash(0x20040 + i), (int)highPage[i]);
  }

  // Highest 24-bit page (0xFFFFF0..0xFFFFFF) is writable.
  target.setFlash(0xFFFFE0, std::vector<uint8_t>(16, 0xAA));
  const std::vector<uint8_t> topPage = byteSeq(0x90, 16);
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0xFFFFF0, topPage));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.rampz(), 0xFF);
  CHECK_EQ(target.lastSpmAddr(), (uint32_t)0xFFFFF0);
  for (uint32_t i = 0; i < 16; i++) {
    CHECK_EQ((int)target.flash(0xFFFFF0 + i), (int)topPage[i]);
    CHECK_EQ((int)target.flash(0xFFFFE0 + i), 0xAA);
  }

  // Out-of-range and cross-page-at-boundary writes reject before activity.
  const int erase1 = target.flashPageEraseCount();
  expectXprogNoActivity(
      s, seq++,
      writeBody(XPRG_MEM_TYPE_APPL, 0, 0x1000000,
                std::vector<uint8_t>(16, 0x11)),
      XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  expectXprogNoActivity(
      s, seq++,
      writeBody(XPRG_MEM_TYPE_APPL, 0, 0xFFFFF1,
                std::vector<uint8_t>(16, 0x22)),
      XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  CHECK_EQ(target.flashPageEraseCount(), erase1);
}
