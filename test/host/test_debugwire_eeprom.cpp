/*
  test_debugwire_eeprom.cpp
  debugWIRE EEPROM mode/ready/page support:
    - vendor params EEPROM_PAGE_SIZE 0x17, EEPROM_MODE 0x1F,
      EEPROM_READY_TIMEOUT_MS 0xE7 defaults/lengths/ranges;
    - EEPM 00 atomic, 01 erase-only, 10 write-only sequences;
    - host page-size grouping for full/partial/unaligned/cross-page writes
      (classic AVR CPU EEPROM is byte-programmable; per-byte EEMPE/EEPE with
      ready polling);
    - EECR.EEPE busy polling up to a configurable timeout, timeout status,
      legacy timeout=0 delay-only fallback, and zero-delay path.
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

}  // namespace

TEST_CASE(debugwire_eeprom_param_defaults_and_validation) {
  Session s = fresh();
  CHECK_EQ((int)s.dwEepPageSize, 1);
  CHECK_EQ((int)s.dwEepMode, 0);
  CHECK_EQ((int)s.dwEepReadyTimeoutMs, 20);
  uint8_t seq = 0x10;

  // Page size: 0..256 power of two; 0/1 select byte fallback.
  const uint16_t goodPages[] = {0, 1, 2, 4, 8, 256, 1};
  for (size_t i = 0; i < sizeof(goodPages) / sizeof(goodPages[0]); i++) {
    std::vector<uint8_t> out = testutil::send(
        s, seq++, param16Body(XPRG_PARAM_DW_EEPROM_PAGE_SIZE, goodPages[i]));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    CHECK_EQ((int)s.dwEepPageSize, (int)goodPages[i]);
  }
  const uint16_t badPages[] = {3, 5, 257, 512, 0xFFFF};
  for (size_t i = 0; i < sizeof(badPages) / sizeof(badPages[0]); i++) {
    std::vector<uint8_t> out = testutil::send(
        s, seq++, param16Body(XPRG_PARAM_DW_EEPROM_PAGE_SIZE, badPages[i]));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                XPRG_ERR_ILLEGAL_PARAM);
    CHECK_EQ((int)s.dwEepPageSize, 1);
  }

  // EEPM mode 0=atomic, 1=erase-only, 2=write-only; 3 reserved rejected.
  const uint8_t goodModes[] = {0, 1, 2, 0};
  for (size_t i = 0; i < sizeof(goodModes); i++) {
    std::vector<uint8_t> out = testutil::send(
        s, seq++, param8Body(XPRG_PARAM_DW_EEPROM_MODE, goodModes[i]));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    CHECK_EQ((int)s.dwEepMode, (int)goodModes[i]);
  }
  const uint8_t badModes[] = {3, 4, 0xFF};
  for (size_t i = 0; i < sizeof(badModes); i++) {
    std::vector<uint8_t> out = testutil::send(
        s, seq++, param8Body(XPRG_PARAM_DW_EEPROM_MODE, badModes[i]));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                XPRG_ERR_ILLEGAL_PARAM);
    CHECK_EQ((int)s.dwEepMode, 0);
  }

  // Ready timeout 0..60000 ms; 0 disables polling (delay-only legacy mode).
  const uint16_t goodTimeouts[] = {0, 5, 60000, 20};
  for (size_t i = 0; i < sizeof(goodTimeouts) / sizeof(goodTimeouts[0]); i++) {
    std::vector<uint8_t> out = testutil::send(
        s, seq++,
        param16Body(XPRG_PARAM_DW_EEPROM_READY_TIMEOUT_MS, goodTimeouts[i]));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    CHECK_EQ((int)s.dwEepReadyTimeoutMs, (int)goodTimeouts[i]);
  }
  std::vector<uint8_t> out = testutil::send(
      s, seq++, param16Body(XPRG_PARAM_DW_EEPROM_READY_TIMEOUT_MS, 60001));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
              XPRG_ERR_ILLEGAL_PARAM);
  CHECK_EQ((int)s.dwEepReadyTimeoutMs, 20);

  // Exact body lengths: missing/extra bytes -> FAILED, no mutation/activity.
  const std::vector<std::vector<uint8_t> > badLen = {
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_DW_EEPROM_PAGE_SIZE, 0x00},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_DW_EEPROM_PAGE_SIZE,
       0x00, 0x02, 0x00},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_DW_EEPROM_MODE},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_DW_EEPROM_MODE, 0x00, 0x00},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_DW_EEPROM_READY_TIMEOUT_MS,
       0x00},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_DW_EEPROM_READY_TIMEOUT_MS,
       0x00, 0x10, 0x00},
  };
  for (const std::vector<uint8_t>& body : badLen) {
    expectXprogNoActivity(s, seq++, body, XPRG_CMD_SET_PARAM,
                          XPRG_ERR_FAILED);
  }
  CHECK_EQ((int)s.dwEepPageSize, 1);
  CHECK_EQ((int)s.dwEepMode, 0);
  CHECK_EQ((int)s.dwEepReadyTimeoutMs, 20);
}

TEST_CASE(debugwire_eeprom_modes_and_page_grouping) {
  Session s = fresh();
  FakeDebugWireTarget target;
  enterConfigured(s, target, 16, 0x10);
  uint8_t seq = 0x30;

  // Default EEPM=00 atomic erase+write for a 4-byte page.
  std::vector<uint8_t> out = testutil::send(
      s, seq++, param16Body(XPRG_PARAM_DW_EEPROM_PAGE_SIZE, 4));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(s, seq++,
                       writeBody(XPRG_MEM_TYPE_EEPROM, 0, 0x0010,
                                 {0x11, 0x22, 0x33, 0x44}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ(target.eepromWriteCount(), 4);
  CHECK_EQ((int)target.eeprom(0x0010), 0x11);
  CHECK_EQ((int)target.eeprom(0x0013), 0x44);

  // Partial/unaligned and cross-page write: page grouping must preserve
  // every byte (no RMW needed for classic AVR byte-granular EEPROM).
  out = testutil::send(s, seq++,
                       writeBody(XPRG_MEM_TYPE_EEPROM, 0, 0x0012,
                                 {0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ(target.eepromWriteCount(), 10);
  CHECK_EQ((int)target.eeprom(0x0010), 0x11);
  CHECK_EQ((int)target.eeprom(0x0011), 0x22);
  CHECK_EQ((int)target.eeprom(0x0012), 0xA1);
  CHECK_EQ((int)target.eeprom(0x0017), 0xA6);
  out = testutil::send(s, seq++, readBody(XPRG_MEM_TYPE_EEPROM, 0x0010, 8));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_READ_MEM, XPRG_ERR_OK,
              {0x11, 0x22, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6});

  // EEPM=01 erase-only (EECR value 0x14/0x12): byte becomes 0xFF.
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_EEPROM_MODE, 1));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_EEPROM, 0, 0x0020, {0x00}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.eeprom(0x0020), 0xFF);
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_EEPROM, 0, 0x0011, {0x00}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.eeprom(0x0011), 0xFF);

  // EEPM=10 write-only (EECR value 0x24/0x22): only 1->0 transitions apply
  // (bitwise AND with erased/previous value), no erase.
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_EEPROM_MODE, 2));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_EEPROM, 0, 0x0010, {0x0F}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.eeprom(0x0010), 0x01);  // 0x11 & 0x0F
  // Write-only on an erased cell writes the value.
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_EEPROM, 0, 0x0030, {0xA5}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.eeprom(0x0030), 0xA5);

  // Back to atomic; byte fallback page size 0/1 writes each byte.
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_EEPROM_MODE, 0));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(
      s, seq++, param16Body(XPRG_PARAM_DW_EEPROM_PAGE_SIZE, 0));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  const int before = target.eepromWriteCount();
  out = testutil::send(s, seq++,
                       writeBody(XPRG_MEM_TYPE_EEPROM, 0, 0x0040,
                                 {0x01, 0x02, 0x03}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ(target.eepromWriteCount() - before, 3);
  CHECK_EQ((int)target.eeprom(0x0040), 0x01);
  CHECK_EQ((int)target.eeprom(0x0042), 0x03);
  CHECK(!target.hostDroveHighOnDw());
  CHECK(!target.vccEverDriven());
}

TEST_CASE(debugwire_eeprom_ready_polling_timeout_and_delay_only) {
  Session s = fresh();
  FakeDebugWireTarget target;
  enterConfigured(s, target, 16, 0x10);
  uint8_t seq = 0x30;

  // Busy 3.4 ms (ATmega328P atomic erase+write typical 3.4 ms), default
  // 5 ms settle/poll interval: one 5 ms delay then EECR.EEPE ready -> OK.
  target.setEepromBusyUs(3400);
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_EEPROM, 0, 0x0010, {0x5A}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ(countMs(5), 1);
  CHECK_EQ((int)target.eeprom(0x0010), 0x5A);

  // Busy 6 ms with 2 ms poll interval and 20 ms timeout: polls after
  // 2/4/6 ms and succeeds once EEPE clears.
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_EEPROM_DELAY_MS, 2));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(s, seq++, param16Body(XPRG_PARAM_DW_EEPROM_READY_TIMEOUT_MS, 20));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  target.setEepromBusyUs(6000);
  hosthal::clearEvents();
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_EEPROM, 0, 0x0011, {0xA5}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ(countMs(2), 3);
  CHECK_EQ((int)target.eeprom(0x0011), 0xA5);

  // Stuck EEPE: polling is bounded by the timeout and returns TIMEOUT.
  target.setEepromStuckBusy(true);
  out = testutil::send(s, seq++, param16Body(XPRG_PARAM_DW_EEPROM_READY_TIMEOUT_MS, 5));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  hosthal::clearEvents();
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_EEPROM, 0, 0x0012, {0x77}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_TIMEOUT);
  CHECK(countMs(2) >= 1);
  CHECK_EQ(countMs(5), 0);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_DEBUGWIRE);
  // Session recovers after the target becomes ready again.
  target.setEepromStuckBusy(false);
  target.setEepromBusyUs(0);
  out = testutil::send(s, seq++, param16Body(XPRG_PARAM_DW_EEPROM_READY_TIMEOUT_MS, 20));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_EEPROM, 0, 0x0013, {0x88}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.eeprom(0x0013), 0x88);

  // Ready timeout 0 selects legacy fixed-delay-only mode (initial delay is
  // still applied, no EECR polling/delays beyond it).
  out = testutil::send(s, seq++, param16Body(XPRG_PARAM_DW_EEPROM_READY_TIMEOUT_MS, 0));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_EEPROM_DELAY_MS, 5));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  target.setEepromBusyUs(10000);
  hosthal::clearEvents();
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_EEPROM, 0, 0x0014, {0x99}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ(countMs(5), 1);
  CHECK_EQ(countMs(1), 0);
  CHECK_EQ((int)target.eeprom(0x0014), 0x99);

  // Zero delay + ready target skips delay calls entirely.
  out = testutil::send(s, seq++, param16Body(XPRG_PARAM_DW_EEPROM_READY_TIMEOUT_MS, 20));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_EEPROM_DELAY_MS, 0));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  target.setEepromBusyUs(0);
  hosthal::clearEvents();
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_EEPROM, 0, 0x0015, {0x42}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ(countMs(5), 0);
  CHECK_EQ(countMs(0), 0);
  CHECK_EQ((int)target.eeprom(0x0015), 0x42);
}
