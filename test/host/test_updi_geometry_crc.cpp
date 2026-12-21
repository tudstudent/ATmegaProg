/*
  test_updi_geometry_crc.cpp
  UPDI host-supplied section geometry, firmware-emulated CRC and section
  erase tests on both frontends:
    - XPRG_PARAM_UPDI_{APP,BOOT,FLASH}_{BASE,SIZE} (0x18..0x1D) defaults,
      exact body-length validation, storage.
    - CRC (XPRG_CMD_CRC) geometry validation (unset/zero/overflow/out of
      datalink/unknown type/inactive session) with no pin activity, and
      CRC-16/CCITT-FALSE correctness over UPDI data-space reads for APP, BOOT
      and FLASH geometries (short, known "123456789" = 0x29B1, multi-chunk
      >256 bytes, non-page-aligned) on NVM v0 (16-bit) and v3 (24-bit),
      including read-only checking and error propagation.
    - APP/BOOT section erase emulation over normal page erases for NVM
      v0/v2/v3/v4/v5/v6, geometry/page-size validation with no pin activity,
      address ignored, isolation of neighboring pages, large 512-byte pages
      and stop-on-first-error behavior.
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
using cmdtest::fresh;
using cmdtest::hasHardwareActivity;

namespace {

std::vector<uint8_t> pattern(uint32_t n, uint8_t seed) {
  std::vector<uint8_t> v(n);
  for (uint32_t i = 0; i < n; i++) v[i] = (uint8_t)(seed + i);
  return v;
}

// Independent CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, no reflection,
// xorout 0). Check value for ASCII "123456789" is 0x29B1.
uint16_t crc16CcittFalse(const std::vector<uint8_t>& data) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < data.size(); i++) {
    crc ^= (uint16_t)((uint16_t)data[i] << 8);
    for (int bit = 0; bit < 8; bit++) {
      if ((crc & 0x8000u) != 0) {
        crc = (uint16_t)((crc << 1) ^ 0x1021u);
      } else {
        crc = (uint16_t)(crc << 1);
      }
    }
  }
  return crc;
}

void fillRange(FakeUpdiTarget& t, uint32_t base, uint32_t len, uint8_t seed) {
  for (uint32_t i = 0; i < len; i++) {
    t.setMem(base + i, (uint8_t)(seed + i));
  }
}

void expectRange(FakeUpdiTarget& t, uint32_t base, uint32_t len, uint8_t seed) {
  for (uint32_t i = 0; i < len; i++) {
    CHECK_EQ((int)t.mem(base + i), (int)(uint8_t)(seed + i));
  }
}

void expectRangeFF(FakeUpdiTarget& t, uint32_t base, uint32_t len) {
  for (uint32_t i = 0; i < len; i++) {
    CHECK_EQ((int)t.mem(base + i), 0xFF);
  }
}

void expectCrcOk(FakeUpdiTarget& target, Session& s, uint8_t& seq,
                 uint8_t crcType, uint32_t base,
                 const std::vector<uint8_t>& data) {
  const size_t logBefore = target.nvmCmdLog().size();
  const int pageWrites = target.pageWriteCount();
  const int flashErases = target.flashPageEraseCount();
  const int eepromErases = target.eepromPageEraseCount();
  const int chipErases = target.chipEraseCount();
  const int fuseWrites = target.fuseWriteCount();

  const uint16_t crc = crc16CcittFalse(data);
  const std::vector<uint8_t> expected = {
      0x00, (uint8_t)(crc & 0xFF), (uint8_t)(crc >> 8)};
  std::vector<uint8_t> out =
      testutil::send(s, seq++, crcBody(crcType));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_CRC, XPRG_ERR_OK, expected);

  // CRC must be read-only: no NVM command writes, erases or page writes, and
  // the target memory content is unchanged.
  CHECK_EQ(target.nvmCmdLog().size(), logBefore);
  CHECK_EQ(target.pageWriteCount(), pageWrites);
  CHECK_EQ(target.flashPageEraseCount(), flashErases);
  CHECK_EQ(target.eepromPageEraseCount(), eepromErases);
  CHECK_EQ(target.chipEraseCount(), chipErases);
  CHECK_EQ(target.fuseWriteCount(), fuseWrites);
  for (uint32_t i = 0; i < data.size(); i++) {
    CHECK_EQ((int)target.mem(base + i), (int)data[i]);
  }
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
  CHECK(!target.vccEverDriven());
}

void setFlashPageSizeParam(Session& s, uint8_t& seq, uint16_t ps) {
  std::vector<uint8_t> out =
      testutil::send(s, seq++, param16Body(XPRG_PARAM_FLPAGESIZE, ps));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
}

}  // namespace

TEST_CASE(updi_section_geometry_param_defaults_and_storage) {
  Session s = fresh();
  CHECK_EQ(s.xprogUpdiAppBase, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiAppSize, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiBootBase, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiBootSize, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiFlashBase, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiFlashSize, (uint32_t)0);

  hosthal::clearEvents();
  uint8_t seq = 0x10;
  struct Param {
    uint8_t id;
    uint32_t value;
    uint32_t* field;
  };
  const Param params[] = {
      {XPRG_PARAM_UPDI_APP_BASE, 0x00800100u, &s.xprogUpdiAppBase},
      {XPRG_PARAM_UPDI_APP_SIZE, 0x00010000u, &s.xprogUpdiAppSize},
      {XPRG_PARAM_UPDI_BOOT_BASE, 0x00810100u, &s.xprogUpdiBootBase},
      {XPRG_PARAM_UPDI_BOOT_SIZE, 0x00002000u, &s.xprogUpdiBootSize},
      {XPRG_PARAM_UPDI_FLASH_BASE, 0x00800000u, &s.xprogUpdiFlashBase},
      {XPRG_PARAM_UPDI_FLASH_SIZE, 0x00018000u, &s.xprogUpdiFlashSize},
  };
  for (size_t i = 0; i < sizeof(params) / sizeof(params[0]); i++) {
    const Param& p = params[i];
    CHECK_EQ((int)*p.field, 0);
    std::vector<uint8_t> out =
        testutil::send(s, seq++, param32Body(p.id, p.value));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    CHECK_EQ(*p.field, p.value);

    // Exact body length 7 (cmd, subcmd, param, 4 value bytes). Truncated or
    // oversized bodies fail without mutating the stored value.
    const uint32_t saved = *p.field;
    const std::vector<uint8_t> full = param32Body(p.id, 0xA5A5A5A5u);
    for (size_t len = 2; len < 9; len++) {
      if (len == 7) continue;
      std::vector<uint8_t> body;
      if (len <= full.size()) {
        body.assign(full.begin(), full.begin() + len);
      } else {
        body = full;
        body.push_back(0x00);
      }
      out = testutil::send(s, seq++, body);
      expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                  XPRG_ERR_FAILED);
      CHECK_EQ(*p.field, saved);
    }
    // Extra trailing byte is also rejected (exact body length).
    std::vector<uint8_t> extra = full;
    extra.push_back(0x5A);
    out = testutil::send(s, seq++, extra);
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
    CHECK_EQ(*p.field, saved);
  }

  // Values are stored as full 32-bit big-endian values and range/overflow is
  // validated at use; storage itself does not touch any pin.
  std::vector<uint8_t> out = testutil::send(
      s, seq++, param32Body(XPRG_PARAM_UPDI_APP_SIZE, 0xFFFFFFFFu));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ(s.xprogUpdiAppSize, (uint32_t)0xFFFFFFFFu);
  out = testutil::send(
      s, seq++, param32Body(XPRG_PARAM_UPDI_APP_SIZE, 0x00010000u));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK(!hasHardwareActivity());
}

TEST_CASE(updi_crc_geometry_validation_no_activity) {
  // Inactive UPDI session is rejected before any pin activity, even with
  // otherwise valid geometry configured.
  {
    Session s = fresh();
    setModeUpdi(s, 0x10);
    uint8_t seq = 0x12;
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_BASE, 0x8000u);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_SIZE, 64u);
    expectXprogNoActivity(s, seq++, crcBody(XPRG_CRC_APP), XPRG_CMD_CRC,
                          XPRG_ERR_FAILED);
    expectXprogNoActivity(s, seq++, {CMD_XPROG, XPRG_CMD_CRC}, XPRG_CMD_CRC,
                          XPRG_ERR_FAILED);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  }

  const char versions[] = {'0', '3'};
  uint8_t rootSeq = 0x20;
  for (char ver : versions) {
    Session s = fresh();
    FakeUpdiTarget target;
    enterUpdi(s, target, ver, rootSeq);
    uint8_t seq = (uint8_t)(rootSeq + 0x10);
    setUpdiParams(s, seq, 0x1000, 64, 32);
    const bool a24 = (ver != '0');
    const uint32_t limit = a24 ? 0x1000000u : 0x10000u;
    const uint32_t fbase = a24 ? 0x800000u : 0x8000u;

    // Geometry defaults are all 0 (unset): APP/BOOT/FLASH all fail with no
    // UPDI pin activity.
    expectXprogNoActivity(s, seq++, crcBody(XPRG_CRC_APP), XPRG_CMD_CRC,
                          XPRG_ERR_FAILED);
    expectXprogNoActivity(s, seq++, crcBody(XPRG_CRC_BOOT), XPRG_CMD_CRC,
                          XPRG_ERR_FAILED);
    expectXprogNoActivity(s, seq++, crcBody(XPRG_CRC_FLASH), XPRG_CMD_CRC,
                          XPRG_ERR_FAILED);

    // Valid bases with zero size are rejected for every section.
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_BASE, fbase);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_BOOT_BASE, fbase + 0x100u);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_FLASH_BASE, fbase + 0x200u);
    expectXprogNoActivity(s, seq++, crcBody(XPRG_CRC_APP), XPRG_CMD_CRC,
                          XPRG_ERR_FAILED);
    expectXprogNoActivity(s, seq++, crcBody(XPRG_CRC_BOOT), XPRG_CMD_CRC,
                          XPRG_ERR_FAILED);
    expectXprogNoActivity(s, seq++, crcBody(XPRG_CRC_FLASH), XPRG_CMD_CRC,
                          XPRG_ERR_FAILED);

    // Out-of-range, end-overrun, wrapping and zero-size geometries.
    struct BadGeom {
      uint32_t base;
      uint32_t size;
    };
    const BadGeom badGeom[] = {
        {limit, 1u},                  // base at datalink limit
        {limit - 1u, 2u},             // end beyond limit
        {limit - 0x40u, 0x80u},       // crosses limit
        {0xFFFFFFF0u, 0x20u},         // base+size wraps 32 bits
        {0xFFFFF000u, 0x2000u},       // wraps / beyond 24-bit
        {0xFFFFFFFFu, 2u},            // base all ones
        {fbase, 0u},                  // zero size
        {0u, 0xFFFFFFFFu},            // huge size
    };
    for (size_t i = 0; i < sizeof(badGeom) / sizeof(badGeom[0]); i++) {
      setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_BASE, badGeom[i].base);
      setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_SIZE, badGeom[i].size);
      expectXprogNoActivity(s, seq++, crcBody(XPRG_CRC_APP), XPRG_CMD_CRC,
                            XPRG_ERR_FAILED);
    }
    // Same rejection for BOOT and FLASH geometry.
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_BOOT_BASE, limit - 1u);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_BOOT_SIZE, 2u);
    expectXprogNoActivity(s, seq++, crcBody(XPRG_CRC_BOOT), XPRG_CMD_CRC,
                          XPRG_ERR_FAILED);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_FLASH_BASE, 0xFFFFFFF0u);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_FLASH_SIZE, 0x20u);
    expectXprogNoActivity(s, seq++, crcBody(XPRG_CRC_FLASH), XPRG_CMD_CRC,
                          XPRG_ERR_FAILED);

    // Strict unknown CRC types fail with no pin activity.
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_BASE, fbase);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_SIZE, 64u);
    const uint8_t badTypes[] = {0, 4, 0x7F, 0xFF};
    for (size_t i = 0; i < sizeof(badTypes) / sizeof(badTypes[0]); i++) {
      expectXprogNoActivity(s, seq++, crcBody(badTypes[i]), XPRG_CMD_CRC,
                            XPRG_ERR_FAILED);
    }
    // Malformed CRC body (length < 3) fails with no pin activity.
    expectXprogNoActivity(s, seq++, {CMD_XPROG, XPRG_CMD_CRC}, XPRG_CMD_CRC,
                          XPRG_ERR_FAILED);

    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
    CHECK_EQ(target.flashPageEraseCount(), 0);
    CHECK_EQ(target.pageWriteCount(), 0);
    CHECK(target.nvmCmdLog().empty());
    CHECK(!target.vccEverDriven());
    rootSeq = (uint8_t)(rootSeq + 1);
  }
}

TEST_CASE(updi_crc_ccitt_false_emulation_app_boot_flash) {
  const std::vector<uint8_t> checkBytes = {
      '1', '2', '3', '4', '5', '6', '7', '8', '9'};
  CHECK_EQ((unsigned)crc16CcittFalse(checkBytes), 0x29B1u);

  const char versions[] = {'0', '3'};
  uint8_t rootSeq = 0x30;
  for (char ver : versions) {
    Session s = fresh();
    FakeUpdiTarget target;
    enterUpdi(s, target, ver, rootSeq);
    uint8_t seq = (uint8_t)(rootSeq + 0x20);
    setUpdiParams(s, seq, 0x1000, 64, 32);
    const bool a24 = (ver != '0');
    const uint32_t fbase = a24 ? 0x800000u : 0x8000u;

    // Known check vector "123456789" -> 0x29B1, returned as {0, lo, hi}.
    const uint32_t knownBase = fbase + 0x10u;
    target.setMemBytes(knownBase, checkBytes);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_BASE, knownBase);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_SIZE,
                 (uint32_t)checkBytes.size());
    expectCrcOk(target, s, seq, XPRG_CRC_APP, knownBase, checkBytes);

    // Short, non-page-aligned, multi-chunk (>256 byte) APP/BOOT/FLASH regions
    // at distinct addresses.
    const uint32_t appBase = fbase + 0x103u;
    const uint32_t bootBase = fbase + 0x401u;
    const uint32_t flashBase = fbase + 0x1005u;
    const std::vector<uint8_t> appData = pattern(300, 0x11);
    const std::vector<uint8_t> bootData = pattern(512, 0x80);
    const std::vector<uint8_t> flashData = pattern(512, 0xE1);
    target.setMemBytes(appBase, appData);
    target.setMemBytes(bootBase, bootData);
    target.setMemBytes(flashBase, flashData);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_BASE, appBase);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_SIZE, (uint32_t)appData.size());
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_BOOT_BASE, bootBase);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_BOOT_SIZE, (uint32_t)bootData.size());
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_FLASH_BASE, flashBase);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_FLASH_SIZE,
                 (uint32_t)flashData.size());

    expectCrcOk(target, s, seq, XPRG_CRC_APP, appBase, appData);
    expectCrcOk(target, s, seq, XPRG_CRC_BOOT, bootBase, bootData);
    expectCrcOk(target, s, seq, XPRG_CRC_FLASH, flashBase, flashData);

    // A single byte at the top of the datalink is a valid geometry.
    const uint32_t limit = a24 ? 0x1000000u : 0x10000u;
    const std::vector<uint8_t> edge = {0x5A};
    target.setMem(limit - 1u, edge[0]);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_FLASH_BASE, limit - 1u);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_FLASH_SIZE, 1u);
    expectCrcOk(target, s, seq, XPRG_CRC_FLASH, limit - 1u, edge);

    CHECK_EQ(target.txFramingErrors(), 0);
    rootSeq = (uint8_t)(rootSeq + 1);
  }
}

TEST_CASE(updi_crc_error_propagation_busy_status_and_phy) {
  // Busy forever on the NVM status poll -> bounded TIMEOUT, no data, no NVM
  // command writes, session stays active.
  {
    Session s = fresh();
    FakeUpdiTarget target;
    enterUpdi(s, target, '3', 0x10);
    uint8_t seq = 0x20;
    setUpdiParams(s, seq, 0x1000, 64, 32);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_BASE, 0x800100u);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_SIZE, 64u);
    target.setMemBytes(0x800100u, pattern(64, 0x33));
    target.setBusyForever(true);
    hosthal::clearEvents();
    std::vector<uint8_t> out =
        testutil::send(s, seq++, crcBody(XPRG_CRC_APP));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_CRC, XPRG_ERR_TIMEOUT);
    CHECK(target.statusReads() > 0 && target.statusReads() < 2000);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
    CHECK(target.nvmCmdLog().empty());
    CHECK_EQ((int)target.mem(0x800100u), 0x33);
  }
  // NVM status error -> FAILED, no data, session stays active.
  {
    Session s = fresh();
    FakeUpdiTarget target;
    enterUpdi(s, target, '3', 0x30);
    uint8_t seq = 0x40;
    setUpdiParams(s, seq, 0x1000, 64, 32);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_BASE, 0x800100u);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_SIZE, 64u);
    target.setMemBytes(0x800100u, pattern(64, 0x44));
    target.setStatusError(true);
    std::vector<uint8_t> out =
        testutil::send(s, seq++, crcBody(XPRG_CRC_APP));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_CRC, XPRG_ERR_FAILED);
    CHECK(target.statusReads() > 0);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
    CHECK(target.nvmCmdLog().empty());
  }
  // PHY response errors during the CRC operation: parity/stop -> FAILED,
  // dropped response -> TIMEOUT; no response data and session stays active.
  const struct {
    int mode;  // 0 parity, 1 stop, 2 drop
    uint8_t expected;
  } phyCases[] = {{0, XPRG_ERR_FAILED}, {1, XPRG_ERR_FAILED},
                  {2, XPRG_ERR_TIMEOUT}};
  uint8_t rootSeq = 0x50;
  for (size_t i = 0; i < sizeof(phyCases) / sizeof(phyCases[0]); i++) {
    Session s = fresh();
    FakeUpdiTarget target;
    enterUpdi(s, target, '0', rootSeq);
    uint8_t seq = (uint8_t)(rootSeq + 0x20);
    setUpdiParams(s, seq, 0x1000, 64, 32);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_BASE, 0x8100u);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_SIZE, 64u);
    target.setMemBytes(0x8100u, pattern(64, 0x55));
    if (phyCases[i].mode == 0) target.corruptNextParity();
    if (phyCases[i].mode == 1) target.corruptNextStop();
    if (phyCases[i].mode == 2) target.dropNextResponse();
    std::vector<uint8_t> out =
        testutil::send(s, seq++, crcBody(XPRG_CRC_APP));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_CRC, phyCases[i].expected);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
    CHECK(target.nvmCmdLog().empty());
    rootSeq = (uint8_t)(rootSeq + 1);
  }
}

TEST_CASE(updi_section_erase_app_boot_emulation_matrix) {
  const char versions[] = {'0', '2', '3', '4', '5', '6'};
  uint8_t rootSeq = 0x10;
  for (char ver : versions) {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setFlashPageSize(64);
    target.setEepromPageSize(32);
    target.setUserRowPageSize(32);
    enterUpdi(s, target, ver, rootSeq);
    uint8_t seq = (uint8_t)(rootSeq + 0x20);
    setUpdiParams(s, seq, 0x1000, 64, 32);
    const bool a24 = (ver != '0');
    const uint32_t fbase = a24 ? 0x800000u : 0x8000u;
    const uint16_t ps = 64;
    const uint32_t appBase = fbase + 0x100u;
    const uint32_t appSize = 4u * ps;
    const uint32_t bootBase = fbase + 0x500u;
    const uint32_t bootSize = 2u * ps;

    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_BASE, appBase);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_SIZE, appSize);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_BOOT_BASE, bootBase);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_BOOT_SIZE, bootSize);

    // Prefill the sections and neighboring pages outside the geometry.
    fillRange(target, appBase - ps, ps, 0x33);
    fillRange(target, appBase, appSize, 0x40);
    fillRange(target, appBase + appSize, ps, 0x44);
    fillRange(target, bootBase - ps, ps, 0x55);
    fillRange(target, bootBase, bootSize, 0x60);
    fillRange(target, bootBase + bootSize, ps, 0x66);

    // APP section erase: 4 normal page erases in ascending order; request
    // address is ignored (deliberately unrelated value here).
    size_t logStart = target.nvmCmdLog().size();
    size_t addrStart = target.flashPageEraseAddrs().size();
    std::vector<uint8_t> out =
        testutil::send(s, seq++, eraseBody(XPRG_ERASE_APP, 0x1234u));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_ERASE, XPRG_ERR_OK);
    CHECK_EQ(target.flashPageEraseCount(), 4);
    CHECK_EQ(target.flashPageEraseAddrs().size() - addrStart, (size_t)4);
    for (uint32_t p = 0; p < 4; p++) {
      CHECK_EQ(target.flashPageEraseAddrs()[addrStart + p],
               appBase + p * ps);
    }
    expectRangeFF(target, appBase, appSize);
    expectRange(target, appBase - ps, ps, 0x33);
    expectRange(target, appBase + appSize, ps, 0x44);
    expectRange(target, bootBase - ps, ps, 0x55);
    expectRange(target, bootBase, bootSize, 0x60);
    expectRange(target, bootBase + bootSize, ps, 0x66);
    std::vector<uint8_t> expectedAppCmds;
    if (ver == '0') {
      expectedAppCmds.assign(4, 0x02);
    } else {
      for (int i = 0; i < 4; i++) {
        expectedAppCmds.push_back(0x08);
        expectedAppCmds.push_back(0x00);
      }
    }
    std::vector<uint8_t> appCmds(target.nvmCmdLog().begin() + logStart,
                                 target.nvmCmdLog().end());
    CHECK_BYTES_EQ(appCmds, expectedAppCmds);

    // BOOT section erase: 2 page erases; APP and neighboring pages untouched.
    fillRange(target, appBase, appSize, 0x77);
    fillRange(target, bootBase, bootSize, 0x88);
    logStart = target.nvmCmdLog().size();
    addrStart = target.flashPageEraseAddrs().size();
    out = testutil::send(s, seq++,
                         eraseBody(XPRG_ERASE_BOOT, 0xCAFEBABEu));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_ERASE, XPRG_ERR_OK);
    CHECK_EQ(target.flashPageEraseCount(), 6);
    CHECK_EQ(target.flashPageEraseAddrs().size() - addrStart, (size_t)2);
    CHECK_EQ(target.flashPageEraseAddrs()[addrStart], bootBase);
    CHECK_EQ(target.flashPageEraseAddrs()[addrStart + 1], bootBase + ps);
    expectRangeFF(target, bootBase, bootSize);
    expectRange(target, appBase, appSize, 0x77);
    expectRange(target, appBase - ps, ps, 0x33);
    expectRange(target, appBase + appSize, ps, 0x44);
    expectRange(target, bootBase - ps, ps, 0x55);
    expectRange(target, bootBase + bootSize, ps, 0x66);
    std::vector<uint8_t> expectedBootCmds;
    if (ver == '0') {
      expectedBootCmds.assign(2, 0x02);
    } else {
      for (int i = 0; i < 2; i++) {
        expectedBootCmds.push_back(0x08);
        expectedBootCmds.push_back(0x00);
      }
    }
    std::vector<uint8_t> bootCmds(target.nvmCmdLog().begin() + logStart,
                                  target.nvmCmdLog().end());
    CHECK_BYTES_EQ(bootCmds, expectedBootCmds);

    CHECK_EQ(target.pageWriteCount(), 0);
    CHECK_EQ(target.chipEraseCount(), 0);
    CHECK_EQ(target.eepromPageEraseCount(), 0);
    CHECK_EQ(target.txFramingErrors(), 0);
    CHECK(!target.vccEverDriven());
    rootSeq = (uint8_t)(rootSeq + 1);
  }
}

TEST_CASE(updi_section_erase_geometry_validation_no_activity) {
  const char versions[] = {'0', '3'};
  uint8_t rootSeq = 0x30;
  for (char ver : versions) {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setFlashPageSize(64);
    enterUpdi(s, target, ver, rootSeq);
    uint8_t seq = (uint8_t)(rootSeq + 0x20);
    setUpdiParams(s, seq, 0x1000, 64, 32);
    const bool a24 = (ver != '0');
    const uint32_t fbase = a24 ? 0x800000u : 0x8000u;

    // Unset geometry (defaults 0/0) -> FAILED with no pin activity.
    expectXprogNoActivity(s, seq++, eraseBody(XPRG_ERASE_APP, fbase),
                          XPRG_CMD_ERASE, XPRG_ERR_FAILED);
    expectXprogNoActivity(s, seq++, eraseBody(XPRG_ERASE_BOOT, fbase),
                          XPRG_CMD_ERASE, XPRG_ERR_FAILED);

    // Zero size -> FAILED with no pin activity.
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_BASE, fbase);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_BOOT_BASE, fbase);
    expectXprogNoActivity(s, seq++, eraseBody(XPRG_ERASE_APP, fbase),
                          XPRG_CMD_ERASE, XPRG_ERR_FAILED);
    expectXprogNoActivity(s, seq++, eraseBody(XPRG_ERASE_BOOT, fbase),
                          XPRG_CMD_ERASE, XPRG_ERR_FAILED);

    // Unaligned base -> FAILED with no pin activity.
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_BASE, fbase + 1u);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_SIZE, 128u);
    expectXprogNoActivity(s, seq++, eraseBody(XPRG_ERASE_APP, fbase),
                          XPRG_CMD_ERASE, XPRG_ERR_FAILED);
    // Size not a multiple of the page size -> FAILED with no pin activity.
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_BASE, fbase);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_SIZE, 100u);
    expectXprogNoActivity(s, seq++, eraseBody(XPRG_ERASE_APP, fbase),
                          XPRG_CMD_ERASE, XPRG_ERR_FAILED);
    // Same alignment rules for BOOT.
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_BOOT_BASE, fbase + 32u);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_BOOT_SIZE, 64u);
    expectXprogNoActivity(s, seq++, eraseBody(XPRG_ERASE_BOOT, fbase),
                          XPRG_CMD_ERASE, XPRG_ERR_FAILED);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_BOOT_BASE, fbase);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_BOOT_SIZE, 65u);
    expectXprogNoActivity(s, seq++, eraseBody(XPRG_ERASE_BOOT, fbase),
                          XPRG_CMD_ERASE, XPRG_ERR_FAILED);

    // Valid geometry/size but invalid FLPAGESIZE (0, odd, non-power-of-two,
    // above the supported 512-byte page bound) -> FAILED with no pin activity.
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_BASE, fbase);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_SIZE, 128u);
    const uint16_t badPageSizes[] = {0, 1, 3, 6, 1024};
    for (size_t i = 0; i < sizeof(badPageSizes) / sizeof(badPageSizes[0]);
         i++) {
      setFlashPageSizeParam(s, seq, badPageSizes[i]);
      expectXprogNoActivity(s, seq++, eraseBody(XPRG_ERASE_APP, fbase),
                            XPRG_CMD_ERASE, XPRG_ERR_FAILED);
    }
    setFlashPageSizeParam(s, seq, 64);

    // Out-of-datalink and overflowing base+size (both 16-bit v0 and 24-bit
    // v3) -> FAILED with no pin activity.
    struct BadGeom {
      uint32_t base;
      uint32_t size;
    };
    const BadGeom badGeom[] = {
        {a24 ? 0xFFFFC0u : 0xFFC0u, 0x80u},  // crosses datalink limit
        {a24 ? 0x1000000u : 0x10000u, 64u},  // base at limit
        {0xFFFFFFF0u, 0x20u},                // base+size wraps 32 bits
        {0xFFFFF000u, 0x2000u},              // beyond 24-bit limit
        {0u, 0xFFFFFFFFu},                   // huge size
    };
    for (size_t i = 0; i < sizeof(badGeom) / sizeof(badGeom[0]); i++) {
      setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_BASE, badGeom[i].base);
      setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_SIZE, badGeom[i].size);
      expectXprogNoActivity(s, seq++, eraseBody(XPRG_ERASE_APP, fbase),
                            XPRG_CMD_ERASE, XPRG_ERR_FAILED);
    }
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_BOOT_BASE,
                 a24 ? 0xFFFFC0u : 0xFFC0u);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_BOOT_SIZE, 0x80u);
    expectXprogNoActivity(s, seq++, eraseBody(XPRG_ERASE_BOOT, fbase),
                          XPRG_CMD_ERASE, XPRG_ERR_FAILED);

    // CONFIG (UPDI has no CONFIG section; TPI-only erase type) and unknown
    // erase types remain FAILED with no pin activity even with valid geometry.
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_BASE, fbase);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_SIZE, 128u);
    expectXprogNoActivity(s, seq++, eraseBody(XPRG_ERASE_CONFIG, fbase),
                          XPRG_CMD_ERASE, XPRG_ERR_FAILED);
    expectXprogNoActivity(s, seq++, eraseBody(0x00, fbase), XPRG_CMD_ERASE,
                          XPRG_ERR_FAILED);
    expectXprogNoActivity(s, seq++, eraseBody(0x7F, fbase), XPRG_CMD_ERASE,
                          XPRG_ERR_FAILED);
    expectXprogNoActivity(s, seq++, eraseBody(0xFF, fbase), XPRG_CMD_ERASE,
                          XPRG_ERR_FAILED);

    CHECK_EQ(target.flashPageEraseCount(), 0);
    CHECK(target.flashPageEraseAddrs().empty());
    CHECK_EQ(target.pageWriteCount(), 0);
    CHECK(target.nvmCmdLog().empty());
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
    CHECK(!target.vccEverDriven());
    rootSeq = (uint8_t)(rootSeq + 1);
  }
}

TEST_CASE(updi_section_erase_stops_on_first_error) {
  // Status error after the first page erase: APP section erase stops
  // immediately, returns FAILED, and leaves the remaining pages untouched.
  const char versions[] = {'0', '3'};
  uint8_t rootSeq = 0x60;
  for (char ver : versions) {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setFlashPageSize(64);
    enterUpdi(s, target, ver, rootSeq);
    uint8_t seq = (uint8_t)(rootSeq + 0x20);
    setUpdiParams(s, seq, 0x1000, 64, 32);
    const bool a24 = (ver != '0');
    const uint32_t fbase = a24 ? 0x800000u : 0x8000u;
    const uint32_t appBase = fbase + 0x100u;
    const uint32_t appSize = 4u * 64u;
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_BASE, appBase);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_SIZE, appSize);
    fillRange(target, appBase, appSize, 0x20);
    target.setStatusErrorAfterFlashErases(1);
    std::vector<uint8_t> out =
        testutil::send(s, seq++, eraseBody(XPRG_ERASE_APP, fbase));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_ERASE, XPRG_ERR_FAILED);
    CHECK_EQ(target.flashPageEraseCount(), 1);
    CHECK_EQ(target.flashPageEraseAddrs().size(), (size_t)1);
    CHECK_EQ(target.flashPageEraseAddrs()[0], appBase);
    expectRangeFF(target, appBase, 64u);
    expectRange(target, appBase + 64u, 3u * 64u, (uint8_t)(0x20 + 64));
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
    rootSeq = (uint8_t)(rootSeq + 1);
  }

  // Stuck-busy NVM status before the first page -> bounded TIMEOUT, no pages
  // erased and session stays active.
  {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setFlashPageSize(64);
    enterUpdi(s, target, '3', 0x70);
    uint8_t seq = 0x80;
    setUpdiParams(s, seq, 0x1000, 64, 32);
    const uint32_t appBase = 0x800100u;
    const uint32_t appSize = 2u * 64u;
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_BASE, appBase);
    setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_SIZE, appSize);
    fillRange(target, appBase, appSize, 0x30);
    target.setBusyForever(true);
    std::vector<uint8_t> out =
        testutil::send(s, seq++, eraseBody(XPRG_ERASE_APP, 0x12345678u));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_ERASE, XPRG_ERR_TIMEOUT);
    CHECK(target.statusReads() > 0 && target.statusReads() < 2000);
    CHECK_EQ(target.flashPageEraseCount(), 0);
    expectRange(target, appBase, appSize, 0x30);
    CHECK(target.nvmCmdLog().empty());
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
  }
}

TEST_CASE(updi_section_erase_large_flash_page_512) {
  Session s = fresh();
  FakeUpdiTarget target;
  target.setFlashPageSize(512);
  target.setEepromPageSize(32);
  enterUpdi(s, target, '3', 0x10);
  uint8_t seq = 0x20;
  setUpdiParams(s, seq, 0x1000, 512, 32);
  const uint32_t ps = 512;
  const uint32_t base = 0x801000u;  // 512-byte aligned
  const uint32_t size = 2u * ps;    // two AVR-Dx-class flash pages
  setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_BASE, base);
  setParam32Ok(s, seq, XPRG_PARAM_UPDI_APP_SIZE, size);
  fillRange(target, base - ps, ps, 0x11);
  fillRange(target, base, size, 0x40);
  fillRange(target, base + size, ps, 0x22);

  std::vector<uint8_t> out =
      testutil::send(s, seq++, eraseBody(XPRG_ERASE_APP, 0));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_ERASE, XPRG_ERR_OK);
  CHECK_EQ(target.flashPageEraseCount(), 2);
  CHECK_EQ(target.flashPageEraseAddrs().size(), (size_t)2);
  CHECK_EQ(target.flashPageEraseAddrs()[0], base);
  CHECK_EQ(target.flashPageEraseAddrs()[1], base + ps);
  expectRangeFF(target, base, size);
  expectRange(target, base - ps, ps, 0x11);
  expectRange(target, base + size, ps, 0x22);
  CHECK_BYTES_EQ(target.nvmCmdLog(),
                 (std::vector<uint8_t>{0x08, 0x00, 0x08, 0x00}));
  CHECK_EQ(target.pageWriteCount(), 0);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
}
