/*
  test_pdi_erase_crc.cpp
  PDI ERASE/CRC/SET_PARAM end-to-end tests via the bit-level FakeXmegaTarget:
  chip/app/boot/EEPROM/page/usersig erases and command mapping, EEPROM
  special erase sequence with EEPPAGESIZE, CONFIG/unknown/malformed rejection,
  CRC APP/BOOT/FLASH command mapping and LUFA response byte order, CRC PHY
  errors and stuck-busy timeout, and NVMBASE param driving NVM register
  accesses.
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
#include "pdi_test_utils.h"

using namespace xprogtest;
using namespace pditest;
using cmdtest::fresh;

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

TEST_CASE(pdi_erase_chip_sections_and_pages) {
  Session s = fresh();
  FakeXmegaTarget target;
  const uint32_t app = FakeXmegaTarget::kAppBase;
  const uint32_t boot = FakeXmegaTarget::kBootBase;
  const uint32_t usr = FakeXmegaTarget::kUsersigBase;
  const uint32_t eep = FakeXmegaTarget::kEepromBase;
  enterPdi(s, target, 0x10);

  // CHIP erase: CMD 0x40 + CTRLA CMDEX; clears memory.
  target.setMem(app, 0x12);
  target.setMem(boot + 0x20, 0x34);
  target.setMem(eep + 0x20, 0x56);
  std::vector<uint8_t> out =
      testutil::send(s, 0x12, eraseBody(XPRG_ERASE_CHIP, 0));
  expectXprog(out, 0x12, XPRG_CMD_ERASE, XPRG_ERR_OK);
  CHECK_EQ(target.lastEraseCmd(), 0x40);
  CHECK_EQ(target.chipEraseCount(), 1);
  CHECK_EQ((int)target.mem(app), 0xFF);
  CHECK_EQ((int)target.mem(boot + 0x20), 0xFF);
  CHECK_EQ((int)target.mem(eep + 0x20), 0xFF);

  // APP (0x20) and BOOT (0x68) section erases.
  target.setMem(app + 0x10, 0x11);
  target.setMem(boot + 0x10, 0x22);
  out = testutil::send(s, 0x14, eraseBody(XPRG_ERASE_APP, app + 0x10));
  expectXprog(out, 0x14, XPRG_CMD_ERASE, XPRG_ERR_OK);
  CHECK_EQ(target.lastEraseCmd(), 0x20);
  CHECK_EQ((int)target.mem(app + 0x10), 0xFF);
  CHECK_EQ((int)target.mem(boot + 0x10), 0x22);

  out = testutil::send(s, 0x16, eraseBody(XPRG_ERASE_BOOT, boot + 0x10));
  expectXprog(out, 0x16, XPRG_CMD_ERASE, XPRG_ERR_OK);
  CHECK_EQ(target.lastEraseCmd(), 0x68);
  CHECK_EQ((int)target.mem(boot + 0x10), 0xFF);

  // APP_PAGE (0x22): clears one 256-byte flash page, not the next page.
  target.setMem(app + 0x105, 0x33);
  target.setMem(app + 0x205, 0x44);
  out = testutil::send(s, 0x18,
                       eraseBody(XPRG_ERASE_APP_PAGE, app + 0x105));
  expectXprog(out, 0x18, XPRG_CMD_ERASE, XPRG_ERR_OK);
  CHECK_EQ(target.lastEraseCmd(), 0x22);
  CHECK_EQ((int)target.mem(app + 0x105), 0xFF);
  CHECK_EQ((int)target.mem(app + 0x205), 0x44);

  // BOOT_PAGE (0x2A).
  target.setMem(boot + 0x30, 0x55);
  target.setMem(boot + 0x130, 0x66);
  out = testutil::send(s, 0x1A, eraseBody(XPRG_ERASE_BOOT_PAGE, boot + 0x30));
  expectXprog(out, 0x1A, XPRG_CMD_ERASE, XPRG_ERR_OK);
  CHECK_EQ(target.lastEraseCmd(), 0x2A);
  CHECK_EQ((int)target.mem(boot + 0x30), 0xFF);
  CHECK_EQ((int)target.mem(boot + 0x130), 0x66);

  // EEPROM_PAGE (0x32): one 32-byte EEPROM page.
  target.setMem(eep + 0x20, 0x77);
  target.setMem(eep + 0x3F, 0x88);
  target.setMem(eep + 0x40, 0x99);
  out = testutil::send(s, 0x1C,
                       eraseBody(XPRG_ERASE_EEPROM_PAGE, eep + 0x20));
  expectXprog(out, 0x1C, XPRG_CMD_ERASE, XPRG_ERR_OK);
  CHECK_EQ(target.lastEraseCmd(), 0x32);
  CHECK_EQ((int)target.mem(eep + 0x20), 0xFF);
  CHECK_EQ((int)target.mem(eep + 0x3F), 0xFF);
  CHECK_EQ((int)target.mem(eep + 0x40), 0x99);

  // USERSIG erase (0x18).
  target.setMem(usr + 4, 0xAB);
  out = testutil::send(s, 0x1E, eraseBody(XPRG_ERASE_USERSIG, usr));
  expectXprog(out, 0x1E, XPRG_CMD_ERASE, XPRG_ERR_OK);
  CHECK_EQ(target.lastEraseCmd(), 0x18);
  CHECK_EQ((int)target.mem(usr + 4), 0xFF);

  // CONFIG (TPI only), unknown types and malformed lengths: FAILED, no pins.
  const size_t framesBefore = target.receivedBytes().size();
  uint8_t seq = 0x20;
  expectXprogNoActivity(s, seq++, eraseBody(XPRG_ERASE_CONFIG, 0),
                        XPRG_CMD_ERASE, XPRG_ERR_FAILED);
  expectXprogNoActivity(s, seq++, eraseBody(0x00, 0), XPRG_CMD_ERASE,
                        XPRG_ERR_FAILED);
  expectXprogNoActivity(s, seq++, eraseBody(0xFF, 0), XPRG_CMD_ERASE,
                        XPRG_ERR_FAILED);
  const std::vector<uint8_t> valid = eraseBody(XPRG_ERASE_CHIP, 0);
  for (size_t len = 2; len < 7; len++) {
    std::vector<uint8_t> body(valid.begin(), valid.begin() + len);
    expectXprogNoActivity(s, seq++, body, XPRG_CMD_ERASE, XPRG_ERR_FAILED);
  }
  CHECK_EQ(target.receivedBytes().size(), framesBefore);
}

TEST_CASE(pdi_erase_eeprom_sequence_and_eep_pagesize_param) {
  Session s = fresh();
  FakeXmegaTarget target;
  const uint32_t eep = FakeXmegaTarget::kEepromBase;
  target.setEepPageSize(16);
  enterPdi(s, target, 0x30);

  // Invalid page size is rejected before any pin activity.
  std::vector<uint8_t> out = testutil::send(
      s, 0x31,
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_EEPPAGESIZE, 0x00, 0x00});
  expectXprog(out, 0x31, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  const size_t framesBefore = target.receivedBytes().size();
  expectXprogNoActivity(s, 0x33, eraseBody(XPRG_ERASE_EEPROM, eep),
                        XPRG_CMD_ERASE, XPRG_ERR_FAILED);
  CHECK_EQ(target.receivedBytes().size(), framesBefore);

  out = testutil::send(
      s, 0x32,
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_EEPPAGESIZE, 0x00, 0x10});
  expectXprog(out, 0x32, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogEepPageSize, 16);

  target.setMem(eep, 0x12);
  target.setMem(eep + 15, 0x34);
  out = testutil::send(s, 0x34, eraseBody(XPRG_ERASE_EEPROM, eep));
  expectXprog(out, 0x34, XPRG_CMD_ERASE, XPRG_ERR_OK);
  CHECK_EQ(target.lastEraseCmd(), 0x30);
  CHECK_EQ(target.eepromEraseCount(), 1);
  CHECK_EQ(target.eepromBufferZeroWrites(), 16);
  CHECK_EQ(target.bufferEraseCount(), 1);
  CHECK_EQ((int)target.mem(eep), 0xFF);
  CHECK_EQ((int)target.mem(eep + 15), 0xFF);
  const std::vector<uint8_t>& log = target.nvmCmdLog();
  CHECK_EQ(log.size(), (size_t)3);
  CHECK_EQ((int)log[0], 0x36);  // ERASEEEPROMPAGEBUFF
  CHECK_EQ((int)log[1], 0x33);  // LOADEEPROMPAGEBUFF
  CHECK_EQ((int)log[2], 0x30);  // ERASEEEPROM
}

TEST_CASE(pdi_crc_types_byte_order_and_errors) {
  Session s = fresh();
  FakeXmegaTarget target;
  target.setCrcResult(0x34, 0x12, 0x56);  // DAT0, DAT1, DAT2
  enterPdi(s, target, 0x40);

  const struct {
    uint8_t type;
    uint8_t cmd;
  } cases[] = {{XPRG_CRC_APP, 0x38},
               {XPRG_CRC_BOOT, 0x39},
               {XPRG_CRC_FLASH, 0x78},
               {0x09, 0x78}};
  uint8_t seq = 0x42;
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
    std::vector<uint8_t> out =
        testutil::send(s, seq, crcBody(cases[i].type));
    // LUFA response: DAT2 (crc >> 16), then low16 little-endian DAT0, DAT1.
    expectXprog(out, seq, XPRG_CMD_CRC, XPRG_ERR_OK,
                {0x56, 0x34, 0x12});
    CHECK_EQ((int)target.lastCrcCmd(), (int)cases[i].cmd);
    seq++;
  }

  const size_t framesBefore = target.receivedBytes().size();
  expectXprogNoActivity(s, seq++, {CMD_XPROG, XPRG_CMD_CRC}, XPRG_CMD_CRC,
                        XPRG_ERR_FAILED);
  CHECK_EQ(target.receivedBytes().size(), framesBefore);

  // Parity error in the CRC response -> FAILED with no data bytes.
  FakeXmegaTarget tPar;
  Session sP = fresh();
  enterPdi(sP, tPar, 0x50);
  tPar.setCrcResult(0x34, 0x12, 0x56);
  tPar.corruptNextParity();
  std::vector<uint8_t> out =
      testutil::send(sP, 0x52, crcBody(XPRG_CRC_APP));
  expectXprog(out, 0x52, XPRG_CMD_CRC, XPRG_ERR_FAILED);

  // Stuck NVM controller busy -> TIMEOUT, no CRC data, bounded polls.
  FakeXmegaTarget tBusy;
  Session sB = fresh();
  enterPdi(sB, tBusy, 0x60);
  tBusy.setBusyForever(true);
  out = testutil::send(sB, 0x62, crcBody(XPRG_CRC_APP));
  expectXprog(out, 0x62, XPRG_CMD_CRC, XPRG_ERR_TIMEOUT);
  CHECK(tBusy.controllerBusyReads() > 0);
  CHECK(tBusy.controllerBusyReads() <= 1000);
}

TEST_CASE(pdi_set_param_nvmbse_drives_nvm_accesses) {
  Session s = fresh();
  FakeXmegaTarget target;
  const uint32_t app = FakeXmegaTarget::kAppBase;
  const uint32_t customBase = 0x01000180;
  target.setNvmBase(customBase);
  target.setMem(app + 0x40, 0x5A);
  enterPdi(s, target, 0x70);

  std::vector<uint8_t> out = testutil::send(
      s, 0x72,
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_NVMBASE,
       0x01, 0x00, 0x01, 0x80});
  expectXprog(out, 0x72, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ(s.xprogNvmBase, customBase);
  out = testutil::send(
      s, 0x74, readBody(XPRG_MEM_TYPE_APPL, app + 0x40, 1));
  expectXprog(out, 0x74, XPRG_CMD_READ_MEM, XPRG_ERR_OK, {0x5A});
  CHECK_EQ(target.lastNvmRegAddress() & ~0x3Fu, customBase);
}

#endif  // SHIELD
