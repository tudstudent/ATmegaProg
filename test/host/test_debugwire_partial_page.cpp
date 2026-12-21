/*
  test_debugwire_partial_page.cpp
  debugWIRE partial/unaligned flash page writes via read-modify-write:
  odd/even offsets and lengths at page boundaries, neighbor preservation,
  RMW read counts, full-page fast path skipping readback, cross-page and
  page-size/config rejection before pin activity, >64 KiB partial pages,
  zero SPM delay, and readback-failure abort before erase/program.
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
                     uint16_t flashPage = 16, uint8_t rampzAddr = 0,
                     uint8_t seq = 0x10) {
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

int countDelayMsEvents() {
  int n = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::DelayMs) n++;
  }
  return n;
}

}  // namespace

TEST_CASE(debugwire_partial_page_rmw_preserves_neighbors) {
  Session s = fresh();
  FakeDebugWireTarget target;
  enterConfigured(s, target, 16, 0, 0x10);
  target.setFlash(0x0030, std::vector<uint8_t>(16, 0xEE));
  target.setFlash(0x0050, std::vector<uint8_t>(16, 0xEE));
  std::vector<uint8_t> expected = byteSeq(0x10, 16);
  target.setFlash(0x0040, expected);

  struct Case {
    uint8_t memType;
    uint32_t addr;
    std::vector<uint8_t> data;
  };
  const std::vector<Case> cases = {
      {XPRG_MEM_TYPE_APPL, 0x0040, {0xA1}},  // page start, odd len
      {XPRG_MEM_TYPE_APPL, 0x0041, {0xB1, 0xB2}},  // odd offset, even len
      {XPRG_MEM_TYPE_BOOT, 0x0043,
       {0xC0, 0xC1, 0xC2, 0xC3, 0xC4}},  // odd offset, odd len
      {XPRG_MEM_TYPE_APPL, 0x0045, {0xD0, 0xD1, 0xD2, 0xD3}},
      {XPRG_MEM_TYPE_BOOT, 0x0048,
       {0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7}},  // to page end
      {XPRG_MEM_TYPE_APPL, 0x004F, {0xF0}},  // last byte only
  };
  uint8_t seq = 0x30;
  for (const Case& c : cases) {
    const int lpmBefore = target.lpmCount();
    const int elpmBefore = target.elpmCount();
    const int eraseBefore = target.flashPageEraseCount();
    const int writeBefore = target.flashPageWriteCount();
    std::vector<uint8_t> out =
        testutil::send(s, seq++, writeBody(c.memType, 0, c.addr, c.data));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
    const uint32_t off = c.addr - 0x0040u;
    for (size_t i = 0; i < c.data.size(); i++) {
      expected[off + i] = c.data[i];
    }
    for (uint32_t i = 0; i < 16; i++) {
      CHECK_EQ((int)target.flash(0x0040 + i), (int)expected[i]);
    }
    // RMW reads the full existing page through debugWIRE once.
    CHECK_EQ(target.lpmCount() - lpmBefore, 16);
    CHECK_EQ(target.elpmCount() - elpmBefore, 0);
    CHECK_EQ(target.flashPageEraseCount() - eraseBefore, 1);
    CHECK_EQ(target.flashPageWriteCount() - writeBefore, 1);
  }
  for (uint32_t i = 0; i < 16; i++) {
    CHECK_EQ((int)target.flash(0x0030 + i), 0xEE);
    CHECK_EQ((int)target.flash(0x0050 + i), 0xEE);
  }

  // Full aligned page write keeps the fast path: no readback instructions.
  const int lpmBeforeFull = target.lpmCount();
  const int elpmBeforeFull = target.elpmCount();
  const int eraseBeforeFull = target.flashPageEraseCount();
  const int writeBeforeFull = target.flashPageWriteCount();
  const std::vector<uint8_t> fullPage = byteSeq(0x60, 16);
  std::vector<uint8_t> out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0040, fullPage));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ(target.lpmCount(), lpmBeforeFull);
  CHECK_EQ(target.elpmCount(), elpmBeforeFull);
  CHECK_EQ(target.flashPageEraseCount() - eraseBeforeFull, 1);
  CHECK_EQ(target.flashPageWriteCount() - writeBeforeFull, 1);
  for (uint32_t i = 0; i < 16; i++) {
    CHECK_EQ((int)target.flash(0x0040 + i), (int)fullPage[i]);
  }

  // With DW_SPM_DELAY_MS=0 a partial write makes no ms delay calls.
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_SPM_DELAY_MS, 0));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  hosthal::clearEvents();
  const int eraseBeforeZero = target.flashPageEraseCount();
  const int writeBeforeZero = target.flashPageWriteCount();
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0044, {0x11, 0x22, 0x33}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ(countDelayMsEvents(), 0);
  std::vector<uint8_t> expectedZero = fullPage;
  expectedZero[4] = 0x11;
  expectedZero[5] = 0x22;
  expectedZero[6] = 0x33;
  for (uint32_t i = 0; i < 16; i++) {
    CHECK_EQ((int)target.flash(0x0040 + i), (int)expectedZero[i]);
  }
  CHECK_EQ(target.flashPageEraseCount() - eraseBeforeZero, 1);
  CHECK_EQ(target.flashPageWriteCount() - writeBeforeZero, 1);
}

TEST_CASE(debugwire_partial_page_validation_and_config_rejections) {
  Session s = fresh();
  FakeDebugWireTarget target;
  enterConfigured(s, target, 16, 0, 0x10);
  const std::vector<uint8_t> orig = byteSeq(0x10, 16);
  target.setFlash(0x0040, orig);
  uint8_t seq = 0x30;
  const int eraseBefore = target.flashPageEraseCount();
  const int writeBefore = target.flashPageWriteCount();

  // Cross-page, over-page, and zero-length requests reject before activity.
  const std::vector<std::vector<uint8_t> > bad = {
      writeBody(XPRG_MEM_TYPE_APPL, 0, 0x004C,
                std::vector<uint8_t>(8, 0xAA)),
      writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0041,
                std::vector<uint8_t>(16, 0xBB)),
      writeBody(XPRG_MEM_TYPE_BOOT, 0, 0x004F, {0xCC, 0xDD}),
      writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0040,
                std::vector<uint8_t>(17, 0xEE)),
      writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0040, {}),
  };
  for (const std::vector<uint8_t>& body : bad) {
    expectXprogNoActivity(s, seq++, body, XPRG_CMD_WRITE_MEM,
                          XPRG_ERR_FAILED);
  }
  CHECK_EQ(target.flashPageEraseCount(), eraseBefore);
  CHECK_EQ(target.flashPageWriteCount(), writeBefore);
  for (uint32_t i = 0; i < 16; i++) {
    CHECK_EQ((int)target.flash(0x0040 + i), (int)orig[i]);
  }

  // FLPAGESIZE must be a power of two 2..256; invalid values fail the
  // write before pin activity.
  const uint16_t badSizes[] = {0, 1, 3, 6, 258};
  for (size_t i = 0; i < sizeof(badSizes) / sizeof(badSizes[0]); i++) {
    const uint16_t ps = badSizes[i];
    std::vector<uint8_t> out =
        testutil::send(s, seq++, param16Body(XPRG_PARAM_FLPAGESIZE, ps));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    CHECK_EQ((int)s.xprogFlashPageSize, (int)ps);
    expectXprogNoActivity(
        s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0040, {0xAA}),
        XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  }
  CHECK_EQ(target.flashPageEraseCount(), eraseBefore);
  CHECK_EQ(target.flashPageWriteCount(), writeBefore);

  // Valid non-default page sizes work (2-byte full page, 32-byte partial).
  std::vector<uint8_t> out =
      testutil::send(s, seq++, param16Body(XPRG_PARAM_FLPAGESIZE, 2));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  target.setFlashPageSize(2);
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0080, {0x12, 0x34}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.flash(0x0080), 0x12);
  CHECK_EQ((int)target.flash(0x0081), 0x34);
  out = testutil::send(s, seq++, param16Body(XPRG_PARAM_FLPAGESIZE, 32));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  target.setFlashPageSize(32);
  const std::vector<uint8_t> page32 = byteSeq(0x55, 32);
  target.setFlash(0x0120, page32);
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0121, {0x66}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  for (uint32_t i = 0; i < 32; i++) {
    const uint8_t want = (i == 1) ? 0x66 : (uint8_t)(0x55 + i);
    CHECK_EQ((int)target.flash(0x0120 + i), (int)want);
  }
  out = testutil::send(s, seq++, param16Body(XPRG_PARAM_FLPAGESIZE, 16));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  target.setFlashPageSize(16);

  // Missing/invalid DW_* configuration rejects full and partial writes
  // before pin activity and leaves flash/counters unchanged.
  target.setFlash(0x0040, orig);
  const int eraseCfg = target.flashPageEraseCount();
  const int writeCfg = target.flashPageWriteCount();

  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_DWDR_ADDR, 0));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  expectXprogNoActivity(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0040, orig),
      XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  expectXprogNoActivity(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0044, {0x77}),
      XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_DWDR_ADDR, 0x31));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);

  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_SPMCSR_ADDR, 0));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  expectXprogNoActivity(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0040, orig),
      XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  expectXprogNoActivity(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0044, {0x77}),
      XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_SPMCSR_ADDR, 0x37));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);

  out = testutil::send(s, seq++, param16Body(XPRG_PARAM_DW_SPM_PC, 0));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  expectXprogNoActivity(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0040, orig),
      XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  expectXprogNoActivity(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0044, {0x77}),
      XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  out = testutil::send(s, seq++, param16Body(XPRG_PARAM_DW_SPM_PC, 0x3F00));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);

  CHECK_EQ(target.flashPageEraseCount(), eraseCfg);
  CHECK_EQ(target.flashPageWriteCount(), writeCfg);
  for (uint32_t i = 0; i < 16; i++) {
    CHECK_EQ((int)target.flash(0x0040 + i), (int)orig[i]);
  }
}

TEST_CASE(debugwire_partial_page_over64k_and_zero_delay) {
  Session s = fresh();
  FakeDebugWireTarget target;
  const uint8_t rampz = 0x3B;
  enterConfigured(s, target, 16, rampz, 0x10);

  // High page 0x20040 with neighboring pages marked.
  const std::vector<uint8_t> highOrig = byteSeq(0x20, 16);
  target.setFlash(0x20030, std::vector<uint8_t>(0x40, 0xEE));
  target.setFlash(0x20040, highOrig);
  uint8_t seq = 0x30;
  int elpm0 = target.elpmCount();
  int lpm0 = target.lpmCount();
  int rw0 = target.rampzWriteCount();
  int erase0 = target.flashPageEraseCount();
  std::vector<uint8_t> out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_BOOT, 0, 0x20045, {0x91, 0x92, 0x93}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  std::vector<uint8_t> expectedHigh = highOrig;
  expectedHigh[5] = 0x91;
  expectedHigh[6] = 0x92;
  expectedHigh[7] = 0x93;
  for (uint32_t i = 0; i < 16; i++) {
    CHECK_EQ((int)target.flash(0x20040 + i), (int)expectedHigh[i]);
  }
  for (uint32_t i = 0; i < 16; i++) {
    CHECK_EQ((int)target.flash(0x20030 + i), 0xEE);
    CHECK_EQ((int)target.flash(0x20050 + i), 0xEE);
  }
  // RMW readback of the 16-byte high page used ELPM through RAMPZ.
  CHECK_EQ(target.elpmCount() - elpm0, 16);
  CHECK_EQ(target.lpmCount() - lpm0, 0);
  CHECK(target.rampzWriteCount() >= rw0 + 4);  // 1 ELPM chunk + 3 SPM phases
  CHECK_EQ((int)target.rampz(), 2);
  CHECK_EQ(target.flashPageEraseCount() - erase0, 1);

  // Page 0xFFF0 touches the 64 KiB boundary exactly: readback still uses LPM
  // and SPM explicitly writes RAMPZ=0 so the adjacent 0x10000 page is safe.
  const std::vector<uint8_t> boundaryOrig = byteSeq(0x30, 16);
  target.setFlash(0xFFF0, boundaryOrig);
  target.setFlash(0x10000, std::vector<uint8_t>(16, 0xBB));
  lpm0 = target.lpmCount();
  elpm0 = target.elpmCount();
  erase0 = target.flashPageEraseCount();
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0xFFFE, {0x71, 0x72}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  std::vector<uint8_t> expectedBoundary = boundaryOrig;
  expectedBoundary[14] = 0x71;
  expectedBoundary[15] = 0x72;
  for (uint32_t i = 0; i < 16; i++) {
    CHECK_EQ((int)target.flash(0xFFF0 + i), (int)expectedBoundary[i]);
  }
  CHECK_EQ(target.lpmCount() - lpm0, 16);
  CHECK_EQ(target.elpmCount(), elpm0);
  CHECK_EQ((int)target.rampz(), 0);
  CHECK_EQ(target.flashPageEraseCount() - erase0, 1);
  for (uint32_t i = 0; i < 16; i++) {
    CHECK_EQ((int)target.flash(0x10000 + i), 0xBB);
  }

  // Partial write on the first page above 64 KiB uses ELPM readback.
  target.setFlash(0x10000, std::vector<uint8_t>(16, 0xBB));
  lpm0 = target.lpmCount();
  elpm0 = target.elpmCount();
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x10005, {0x41, 0x42}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  for (uint32_t i = 0; i < 16; i++) {
    uint8_t want = 0xBB;
    if (i == 5) want = 0x41;
    if (i == 6) want = 0x42;
    CHECK_EQ((int)target.flash(0x10000 + i), (int)want);
  }
  CHECK_EQ(target.elpmCount() - elpm0, 16);
  CHECK_EQ(target.lpmCount(), lpm0);
  CHECK_EQ((int)target.rampz(), 1);

  // Zero SPM delay partial write: no ms delay events at all.
  target.setFlash(0x0040, std::vector<uint8_t>(16, 0xCC));
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_SPM_DELAY_MS, 0));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  hosthal::clearEvents();
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0044, {0x51}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ(countDelayMsEvents(), 0);
  for (uint32_t i = 0; i < 16; i++) {
    const uint8_t want = (i == 4) ? 0x51 : 0xCC;
    CHECK_EQ((int)target.flash(0x0040 + i), (int)want);
  }
}

TEST_CASE(debugwire_partial_page_readback_failure_aborts_before_program) {
  Session s = fresh();
  FakeDebugWireTarget target;
  enterConfigured(s, target, 16, 0, 0x10);
  const std::vector<uint8_t> orig = byteSeq(0x40, 16);
  target.setFlash(0x0040, orig);
  const int eraseBefore = target.flashPageEraseCount();
  const int writeBefore = target.flashPageWriteCount();
  target.dropNextResponse();
  std::vector<uint8_t> out = testutil::send(
      s, 0x30, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0044, {0xAA}));
  expectXprog(out, 0x30, XPRG_CMD_WRITE_MEM, XPRG_ERR_TIMEOUT);
  CHECK_EQ(target.flashPageEraseCount(), eraseBefore);
  CHECK_EQ(target.flashPageWriteCount(), writeBefore);
  for (uint32_t i = 0; i < 16; i++) {
    CHECK_EQ((int)target.flash(0x0040 + i), (int)orig[i]);
  }
}
