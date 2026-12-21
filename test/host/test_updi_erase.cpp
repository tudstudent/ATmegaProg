/*
  test_updi_erase.cpp
  UPDI NVMCTRL version matrix (SIB NVM types 0/2/3/4/5/6) and erase tests:
  flash/EEPROM/userrow command sequences per version, XPROG ERASE types
  (chip/APP_PAGE/BOOT_PAGE/EEPROM/EEPROM_PAGE/USERSIG), unset-geometry
  APP/BOOT section erases, CONFIG/unknown types, page-size validation,
  busy/error handling and unset-geometry CRC rejection.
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

void expectWriteOk(Session& s, uint8_t& seq, uint8_t memType,
                   uint8_t mode, uint32_t addr,
                   const std::vector<uint8_t>& data) {
  std::vector<uint8_t> out =
      testutil::send(s, seq, writeBody(memType, mode, addr, data));
  expectXprog(out, seq, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  seq++;
}

void expectEraseOk(Session& s, uint8_t& seq, uint8_t type, uint32_t addr) {
  std::vector<uint8_t> out =
      testutil::send(s, seq, eraseBody(type, addr));
  expectXprog(out, seq, XPRG_CMD_ERASE, XPRG_ERR_OK);
  seq++;
}

void expectNoActivity(Session& s, uint8_t& seq, const std::vector<uint8_t>& body,
                      uint8_t subcmd, uint8_t status) {
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(s, seq++, body);
  expectXprog(out, (uint8_t)(seq - 1), subcmd, status);
  CHECK(!hasHardwareActivity());
}

void checkNonZeroCmds(const FakeUpdiTarget& t, size_t from,
                      const std::vector<uint8_t>& expected) {
  std::vector<uint8_t> nz;
  const std::vector<uint8_t>& log = t.nvmCmdLog();
  for (size_t i = from; i < log.size(); i++) {
    if (log[i] != 0x00) nz.push_back(log[i]);
  }
  CHECK_BYTES_EQ(nz, expected);
}

bool logContains(const FakeUpdiTarget& t, size_t from, uint8_t cmd) {
  const std::vector<uint8_t>& log = t.nvmCmdLog();
  for (size_t i = from; i < log.size(); i++) {
    if (log[i] == cmd) return true;
  }
  return false;
}

std::vector<uint8_t> expectedFlashCmds(char ver) {
  switch (ver) {
    case '0': return {0x04, 0x01};
    case '2': return {0x02};
    case '3': return {0x0F, 0x04};
    case '4': return {0x02};
    case '5': return {0x0F, 0x04};
    default:  return {0x02};
  }
}

std::vector<uint8_t> expectedEepromCmds(char ver) {
  switch (ver) {
    case '0': return {0x04, 0x03};
    case '2': return {0x13};
    case '3': return {0x0F, 0x15};
    case '4': return {0x13};
    case '5': return {0x0F, 0x15};
    default:  return {0x13};
  }
}

std::vector<uint8_t> expectedUserRowCmds(char ver) {
  switch (ver) {
    case '0': return {0x04, 0x03};
    case '2': return {0x02};
    case '3': return {0x0F, 0x04};
    case '4': return {0x02};
    case '5': return {0x0F, 0x04};
    default:  return {0x02};
  }
}

}  // namespace

TEST_CASE(updi_nvm_version_matrix_flash_eeprom_userrow_fuse) {
  const char versions[] = {'0', '2', '3', '4', '5', '6'};
  uint8_t rootSeq = 0x10;
  for (char ver : versions) {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setFlashPageSize(64);
    target.setEepromPageSize(32);
    target.setUserRowPageSize(32);
    enterUpdi(s, target, ver, rootSeq);
    CHECK_EQ((int)s.xprogUpdiNvmVer, (int)ver);
    const bool addr24 = (ver != '0');
    CHECK(((s.xprogUpdiFlags & XPROG_UPDI_FLAG_ADDR24) != 0) == addr24);
    uint8_t seq = (uint8_t)(rootSeq + 0x20);
    setUpdiParams(s, seq, 0x1000, 64, 32);
    const uint32_t fbase = addr24 ? 0x800000u : 0x8000u;

    // Flash page write path per SIB NVM version.
    size_t mark = target.nvmCmdLog().size();
    std::vector<uint8_t> page = pattern(64, 0x10);
    expectWriteOk(s, seq, XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
                  fbase, page);
    CHECK_EQ((int)target.mem(fbase), (int)page[0]);
    CHECK_EQ((int)target.mem(fbase + 63), (int)page[63]);
    checkNonZeroCmds(target, mark, expectedFlashCmds(ver));
    expectRead(s, seq++, XPRG_MEM_TYPE_DATA, fbase, 4,
               {page[0], page[1], page[2], page[3]});

    // EEPROM write path per version.
    mark = target.nvmCmdLog().size();
    std::vector<uint8_t> ee = pattern(8, 0x20);
    expectWriteOk(s, seq, XPRG_MEM_TYPE_EEPROM,
                  XPRG_WRITE_MODE_ERASE | XPRG_WRITE_MODE_WRITE, 0x1400, ee);
    for (uint8_t i = 0; i < 8; i++) {
      CHECK_EQ((int)target.mem(0x1400 + i), (int)ee[i]);
    }
    checkNonZeroCmds(target, mark, expectedEepromCmds(ver));

    // User row write path per version.
    mark = target.nvmCmdLog().size();
    std::vector<uint8_t> ur = pattern(32, 0x30);
    expectWriteOk(s, seq, XPRG_MEM_TYPE_USERSIG, XPRG_WRITE_MODE_WRITE,
                  0x1300, ur);
    for (uint8_t i = 0; i < 32; i++) {
      CHECK_EQ((int)target.mem(0x1300 + i), (int)ur[i]);
    }
    checkNonZeroCmds(target, mark, expectedUserRowCmds(ver));

    // Fuse / lock byte writes (v0 uses NVM ADDR/DATA + WRITE_FUSE).
    mark = target.nvmCmdLog().size();
    expectWriteOk(s, seq, XPRG_MEM_TYPE_FUSE, 0, 0x1280, {0xAA});
    expectWriteOk(s, seq, XPRG_MEM_TYPE_LOCKBITS, 0, 0x128A, {0x55});
    CHECK_EQ((int)target.mem(0x1280), 0xAA);
    CHECK_EQ((int)target.mem(0x128A), 0x55);
    if (ver == '0') {
      CHECK_EQ(target.fuseWriteCount(), 2);
      CHECK(logContains(target, mark, 0x07));
    } else {
      CHECK(logContains(target, mark, 0x13) || logContains(target, mark, 0x15));
    }
    CHECK_EQ(target.txFramingErrors(), 0);
    rootSeq = (uint8_t)(rootSeq + 1);
  }
}

TEST_CASE(updi_erase_types_all_nvm_versions) {
  const char versions[] = {'0', '2', '3', '4', '5', '6'};
  uint8_t rootSeq = 0x50;
  for (char ver : versions) {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setFlashPageSize(64);
    target.setEepromPageSize(32);
    target.setUserRowPageSize(32);
    enterUpdi(s, target, ver, rootSeq);
    uint8_t seq = (uint8_t)(rootSeq + 0x20);
    setUpdiParams(s, seq, 0x1000, 64, 32);
    const bool addr24 = (ver != '0');
    const uint32_t fbase = addr24 ? 0x800000u : 0x8000u;

    // Chip erase clears flash/EEPROM/userrow, preserving fuses.
    target.setMem(fbase, 0x41);
    target.setMem(fbase + 63, 0x42);
    target.setMem(0x1400, 0x43);
    target.setMem(0x1300, 0x44);
    target.setMem(0x1280, 0x45);
    size_t mark = target.nvmCmdLog().size();
    expectEraseOk(s, seq, XPRG_ERASE_CHIP, 0);
    CHECK_EQ((int)target.mem(fbase), 0xFF);
    CHECK_EQ((int)target.mem(fbase + 63), 0xFF);
    CHECK_EQ((int)target.mem(0x1400), 0xFF);
    CHECK_EQ((int)target.mem(0x1300), 0xFF);
    CHECK_EQ((int)target.mem(0x1280), 0x45);
    CHECK_EQ(target.chipEraseCount(), 1);
    const uint8_t chipCmd = (ver == '0') ? 0x05 : 0x20;
    CHECK(logContains(target, mark, chipCmd));
    if (ver == '3' || ver == '5') CHECK(logContains(target, mark, 0x1F));

    // Application/boot page erase (dummy-write ordering per version).
    target.setMem(fbase, 0x51);
    target.setMem(fbase + 63, 0x52);
    expectEraseOk(s, seq, XPRG_ERASE_APP_PAGE, fbase);
    CHECK_EQ((int)target.mem(fbase), 0xFF);
    CHECK_EQ((int)target.mem(fbase + 63), 0xFF);
    CHECK_EQ(target.flashPageEraseCount(), 1);
    target.setMem(fbase + 64, 0x53);
    expectEraseOk(s, seq, XPRG_ERASE_BOOT_PAGE, fbase + 64);
    CHECK_EQ((int)target.mem(fbase + 64), 0xFF);
    CHECK_EQ(target.flashPageEraseCount(), 2);

    // Whole EEPROM erase.
    target.setMem(0x1400, 0x61);
    target.setMem(0x141F, 0x62);
    expectEraseOk(s, seq, XPRG_ERASE_EEPROM, 0);
    CHECK_EQ((int)target.mem(0x1400), 0xFF);
    CHECK_EQ((int)target.mem(0x141F), 0xFF);
    CHECK_EQ(target.eepromEraseCount(), 1);

    // EEPROM page erase.
    target.setMem(0x1420, 0x63);
    target.setMem(0x143F, 0x64);
    expectEraseOk(s, seq, XPRG_ERASE_EEPROM_PAGE, 0x1420);
    CHECK_EQ((int)target.mem(0x1420), 0xFF);
    CHECK_EQ((int)target.mem(0x143F), 0xFF);
    if (ver == '3' || ver == '5') CHECK_EQ(target.eepromPageEraseCount(), 1);

    // User row erase.
    target.setMem(0x1300, 0x71);
    target.setMem(0x131F, 0x72);
    expectEraseOk(s, seq, XPRG_ERASE_USERSIG, 0x1300);
    CHECK_EQ((int)target.mem(0x1300), 0xFF);
    CHECK_EQ((int)target.mem(0x131F), 0xFF);

    // Unsupported section/config/unknown erase types fail with no activity.
    expectNoActivity(s, seq, eraseBody(XPRG_ERASE_APP, 0),
                     XPRG_CMD_ERASE, XPRG_ERR_FAILED);
    expectNoActivity(s, seq, eraseBody(XPRG_ERASE_BOOT, 0),
                     XPRG_CMD_ERASE, XPRG_ERR_FAILED);
    expectNoActivity(s, seq, eraseBody(XPRG_ERASE_CONFIG, 0),
                     XPRG_CMD_ERASE, XPRG_ERR_FAILED);
    expectNoActivity(s, seq, eraseBody(0x7F, 0),
                     XPRG_CMD_ERASE, XPRG_ERR_FAILED);

    // Invalid EEPROM page size for page erase -> FAILED before any pin work.
    std::vector<uint8_t> out =
        testutil::send(s, seq++, param16Body(XPRG_PARAM_EEPPAGESIZE, 0));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    expectNoActivity(s, seq, eraseBody(XPRG_ERASE_EEPROM_PAGE, 0x1420),
                     XPRG_CMD_ERASE, XPRG_ERR_FAILED);
    out = testutil::send(s, seq++, param16Body(XPRG_PARAM_EEPPAGESIZE, 32));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    CHECK_EQ(target.txFramingErrors(), 0);
    rootSeq = (uint8_t)(rootSeq + 1);
  }
}

TEST_CASE(updi_erase_busy_timeout_status_error_and_crc_unset_geometry) {
  // Busy forever on ERASE CHIP -> bounded TIMEOUT.
  {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setBusyForever(true);
    enterUpdi(s, target, '0', 0x10);
    uint8_t seq = 0x20;
    setUpdiParams(s, seq);
    hosthal::clearEvents();
    std::vector<uint8_t> out =
        testutil::send(s, seq++, eraseBody(XPRG_ERASE_CHIP, 0));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_ERASE, XPRG_ERR_TIMEOUT);
    CHECK(target.statusReads() > 0 && target.statusReads() < 2000);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
  }
  // NVM write-error status on erase -> FAILED.
  {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setStatusError(true);
    enterUpdi(s, target, '3', 0x30);
    uint8_t seq = 0x40;
    setUpdiParams(s, seq);
    std::vector<uint8_t> out =
        testutil::send(s, seq++, eraseBody(XPRG_ERASE_CHIP, 0));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_ERASE, XPRG_ERR_FAILED);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
  }
  // CRC emulation requires host-supplied geometry; with defaults (0 = unset)
  // XPROG CRC returns FAILED with no pin activity.
  {
    Session s = fresh();
    FakeUpdiTarget target;
    enterUpdi(s, target, '0', 0x50);
    uint8_t seq = 0x60;
    setUpdiParams(s, seq);
    expectNoActivity(s, seq, {CMD_XPROG, XPRG_CMD_CRC, XPRG_CRC_APP},
                     XPRG_CMD_CRC, XPRG_ERR_FAILED);
    expectNoActivity(s, seq, {CMD_XPROG, XPRG_CMD_CRC, XPRG_CRC_BOOT},
                     XPRG_CMD_CRC, XPRG_ERR_FAILED);
    expectNoActivity(s, seq, {CMD_XPROG, XPRG_CMD_CRC, XPRG_CRC_FLASH},
                     XPRG_CMD_CRC, XPRG_ERR_FAILED);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
  }
}
