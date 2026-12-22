/*
  test_legacy_device_params.cpp
  AVR061/AVR068 legacy CMD_SET_DEVICE_PARAMETERS (0x04) active-field tests:
  every legacy field that has a STK500v2 per-command counterpart is used as a
  fallback/gate/bound only when legacy params are loaded and the per-command
  field is absent/zero:
    - progType / parMode gate ISP+HSP serial and full-parallel HVPP entry;
    - flashPollVal1/2, eepromPollVal1/2, polling and selfTimed feed ENTER and
      PROGRAM_FLASH/EEPROM termination and poll-value fallbacks;
    - flashSize/eepromSize/pageSize bound ISP/HVPP/HVSP memory accesses and
      page-mode writes;
    - fuseBytes/lockBytes bound fuse/lock operations (ISP/HVPP/HVSP).
  deviceCode/revision are identity metadata stored verbatim; standard
  STK500v2 behavior is unchanged when 0x04 was never sent.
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
#include "isp_test_utils.h"
#include "hvpp_test_utils.h"
#include "hvsp_test_utils.h"

using namespace isptest;
using cmdtest::expectSimpleResponse;
using cmdtest::fresh;
using cmdtest::hasHardwareActivity;

namespace {

enum LegacyField {
  L_PAR_MODE = 0,  // index into body bytes (cmd excluded)
  L_POLLING = 3,
  L_SELFTIMED = 4,
};

struct LegacyCfg {
  uint8_t cmd = CMD_SET_DEVICE_PARAMETERS;
  uint8_t deviceCode = 0x41;
  uint8_t revision = 0;
  uint8_t progType = 0;
  uint8_t parMode = 1;
  uint8_t polling = 1;
  uint8_t selfTimed = 1;
  uint8_t lockBytes = 1;
  uint8_t fuseBytes = 3;
  uint8_t flashPollVal1 = 0;
  uint8_t flashPollVal2 = 0;
  uint8_t eepromPollVal1 = 0;
  uint8_t eepromPollVal2 = 0;
  uint16_t pageSize = 0;
  uint16_t eepromSize = 0;
  uint32_t flashSize = 0;
};

std::vector<uint8_t> legacyBody(const LegacyCfg& c) {
  return {
      c.cmd, c.deviceCode, c.revision, c.progType, c.parMode, c.polling,
      c.selfTimed, c.lockBytes, c.fuseBytes, c.flashPollVal1,
      c.flashPollVal2, c.eepromPollVal1, c.eepromPollVal2,
      (uint8_t)(c.pageSize >> 8), (uint8_t)c.pageSize,
      (uint8_t)(c.eepromSize >> 8), (uint8_t)c.eepromSize,
      (uint8_t)(c.flashSize >> 24), (uint8_t)(c.flashSize >> 16),
      (uint8_t)(c.flashSize >> 8), (uint8_t)c.flashSize};
}

void loadLegacy(Session& s, const LegacyCfg& c, uint8_t seq) {
  std::vector<uint8_t> out = testutil::send(s, seq, legacyBody(c));
  expectSimpleResponse(out, seq, CMD_SET_DEVICE_PARAMETERS, STATUS_CMD_OK);
  CHECK_EQ(s.deviceParamsLoaded, true);
}

std::vector<uint8_t> enterIspBody(uint8_t pollValue, uint8_t pollIndex) {
  return {CMD_ENTER_PROGMODE_ISP, 200, 0, 0, 2, 0, pollValue, pollIndex,
          0xAC, 0x53, 0x00, 0x00};
}

int countDelayMs(uint32_t ms) {
  int n = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::DelayMs && e.a == ms) n++;
  }
  return n;
}

}  // namespace

TEST_CASE(legacy_progtype_parmode_gate_serial_and_parallel) {
  // progType=1 (parallel only): ISP and HVSP serial entry are rejected
  // before any pin activity; progType=0 permits ISP entry.
  Session s = fresh();
  LegacyCfg c;
  c.progType = 1;
  loadLegacy(s, c, 0x20);
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(s, 0x21, enterIspBody(0x53, 3));
  expectSimpleResponse(out, 0x21, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_ENTER_PROGMODE_ISP);
  CHECK(!hasHardwareActivity());
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);

  hosthal::clearEvents();
  out = testutil::send(s, 0x22,
                       {CMD_ENTER_PROGMODE_HVSP, 0, 0, 0, 0, 0, 0, 0, 0});
  expectSimpleResponse(out, 0x22, CMD_ENTER_PROGMODE_HVSP, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_ENTER_PROGMODE_HVSP);
  CHECK(!hasHardwareActivity());

  // progType=0 allows ISP entry (duration 0 hardware SPI on direct header).
  c.progType = 0;
  loadLegacy(s, c, 0x23);
  s.PARAM_SCK_DURATION_VAL = 0;
  hosthal::setSpiFixedResponse(0x53);
  hosthal::clearEvents();
  out = testutil::send(s, 0x24, enterIspBody(0x53, 3));
  expectSimpleResponse(out, 0x24, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_ISP);
  out = testutil::send(s, 0x25, {CMD_LEAVE_PROGMODE_ISP, 0, 0});
  expectSimpleResponse(out, 0x25, CMD_LEAVE_PROGMODE_ISP, STATUS_CMD_OK);

  // parMode=0 (pseudo-parallel/serial only): HVPP full-parallel entry is
  // rejected with no hardware activity.
  Session p = fresh();
  p.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hvpptest::driveRdy(true);
  LegacyCfg ppc;
  ppc.parMode = 0;
  loadLegacy(p, ppc, 0x30);
  hosthal::clearEvents();
  out = testutil::send(p, 0x31,
                       {CMD_ENTER_PROGMODE_PP, 10, 0, 6, 0, 0, 0, 0});
  expectSimpleResponse(out, 0x31, CMD_ENTER_PROGMODE_PP, STATUS_CMD_FAILED);
  CHECK_EQ((int)p.STKError, CMD_ENTER_PROGMODE_PP);
  CHECK(!hasHardwareActivity());
  CHECK_EQ((int)p.progMode, (int)STK_PROGMODE_NONE);

  // parMode=1 permits HVPP entry.
  ppc.parMode = 1;
  loadLegacy(p, ppc, 0x32);
  hosthal::clearEvents();
  out = testutil::send(p, 0x33,
                       {CMD_ENTER_PROGMODE_PP, 10, 0, 6, 0, 0, 0, 0});
  expectSimpleResponse(out, 0x33, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ((int)p.progMode, (int)STK_PROGMODE_HVPP);
}

TEST_CASE(legacy_enter_poll_fallback_and_polling_gate) {
  // ENTER with pollValue=0/pollIndex=0 falls back to the AVR ISP ENTER sync
  // value 0x53 (NOT legacy flashPollVal1/2, which are memory readback poll
  // values per AVR061 Table 5) and enables pollIndex=3 when devicePolling != 0.
  {
    Session s = fresh();
    LegacyCfg c;
    c.flashPollVal1 = 0x5A;
    c.flashPollVal2 = 0x33;
    loadLegacy(s, c, 0x30);
    s.PARAM_SCK_DURATION_VAL = 0;
    hosthal::setSpiFixedResponse(0x53);
    hosthal::clearEvents();
    std::vector<uint8_t> out =
        testutil::send(s, 0x31, enterIspBody(0x00, 0));
    expectSimpleResponse(out, 0x31, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
    CHECK_EQ((int)s.STKP_pollValue, 0x53);
    CHECK_EQ((int)s.STKP_pollIndex, 3);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_ISP);
  }
  // Even when the memory readback poll values are 0x77, ENTER still uses
  // the AVR sync value 0x53; a target answering 0x77 cannot enter.
  {
    Session s = fresh();
    LegacyCfg c;
    c.flashPollVal1 = 0x00;
    c.flashPollVal2 = 0x77;
    loadLegacy(s, c, 0x32);
    s.PARAM_SCK_DURATION_VAL = 0;
    hosthal::setSpiFixedResponse(0x53);
    hosthal::clearEvents();
    std::vector<uint8_t> out =
        testutil::send(s, 0x33, enterIspBody(0x00, 0));
    expectSimpleResponse(out, 0x33, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
    CHECK_EQ((int)s.STKP_pollValue, 0x53);
    CHECK_EQ((int)s.STKP_pollIndex, 3);
  }
  // devicePolling=0 leaves pollIndex at 0 (no automatic polling); the sync
  // fallback still stores 0x53, never flashPollVal1/2.
  {
    Session s = fresh();
    LegacyCfg c;
    c.polling = 0;
    c.flashPollVal1 = 0x5A;
    loadLegacy(s, c, 0x34);
    s.PARAM_SCK_DURATION_VAL = 0;
    hosthal::setSpiFixedResponse(0x00);
    hosthal::clearEvents();
    std::vector<uint8_t> out =
        testutil::send(s, 0x35, enterIspBody(0x00, 0));
    expectSimpleResponse(out, 0x35, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
    CHECK_EQ((int)s.STKP_pollValue, 0x53);
    CHECK_EQ((int)s.STKP_pollIndex, 0);
  }
}

TEST_CASE(legacy_flash_eeprom_poll_value_fallbacks) {
  // Flash word write with per-command poll1=0 uses legacy flashPollVal1:
  // queue poll responses 0x5A then 0x00, requiring TWO 4-byte polls (16
  // total SPI transfers including the 8 write transfers); pollVal 0 would
  // have accepted the first 0x5A response immediately (12 transfers).
  {
    Session s = preparedIsp();
    LegacyCfg c;
    c.flashPollVal1 = 0x5A;
    c.flashSize = 0x1000;
    loadLegacy(s, c, 0x40);
    s.STKP_address = 0;
    hosthal::clearEvents();
    std::vector<uint8_t> resp(8, 0x00);
    resp.insert(resp.end(), {0, 0, 0, 0x5A, 0, 0, 0, 0x00});
    hosthal::queueSpiResponse(resp);
    std::vector<uint8_t> out = testutil::send(
        s, 0x41,
        {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0x04, 0x03, 0x40, 0x4C, 0x20,
         0x00, 0x00, 0x11, 0x22});
    expectSimpleResponse(out, 0x41, CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK);
    CHECK_EQ(countSpiTransfers(), 16);
    const std::vector<uint8_t> mosi = spiMosi();
    CHECK_EQ((int)mosi[8], 0x20);   // first poll command
    CHECK_EQ((int)mosi[12], 0x20);  // second poll command (0x5A != 0x00)
  }
  // EEPROM byte write with per-command poll2=0 uses legacy
  // eepromPollVal1 (queue 0xA5 then 0x00 -> two polls, 12 transfers).
  {
    Session s = preparedIsp();
    LegacyCfg c;
    c.eepromPollVal1 = 0xA5;
    c.eepromSize = 0x100;
    loadLegacy(s, c, 0x42);
    s.STKP_address = 0;
    hosthal::clearEvents();
    std::vector<uint8_t> resp(4, 0x00);
    resp.insert(resp.end(), {0, 0, 0, 0xA5, 0, 0, 0, 0x00});
    hosthal::queueSpiResponse(resp);
    std::vector<uint8_t> out = testutil::send(
        s, 0x43,
        {CMD_PROGRAM_EEPROM_ISP, 0x00, 0x01, 0x04, 0x05, 0xC1, 0xC2, 0xA0,
         0x00, 0x00, 0x33});
    expectSimpleResponse(out, 0x43, CMD_PROGRAM_EEPROM_ISP, STATUS_CMD_OK);
    CHECK_EQ(countSpiTransfers(), 12);
    const std::vector<uint8_t> mosi = spiMosi();
    CHECK_EQ((int)mosi[4], 0xA0);   // first poll command (pollVal2 fallback)
    CHECK_EQ((int)mosi[8], 0xA0);   // second poll command
  }
  // Per-command poll value is authoritative: poll1=0x33 overrides legacy
  // 0x5A (first response 0x5A != 0x33 stops after one poll: 12 transfers;
  // a firmware wrongly using legacy 0x5A would poll twice = 16 transfers).
  {
    Session s = preparedIsp();
    LegacyCfg c;
    c.flashPollVal1 = 0x5A;
    c.flashSize = 0x1000;
    loadLegacy(s, c, 0x44);
    s.STKP_address = 0;
    hosthal::clearEvents();
    std::vector<uint8_t> resp(8, 0x00);
    resp.insert(resp.end(), {0, 0, 0, 0x5A, 0, 0, 0, 0x33});
    hosthal::queueSpiResponse(resp);
    std::vector<uint8_t> out = testutil::send(
        s, 0x45,
        {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0x04, 0x03, 0x40, 0x4C, 0x20,
         0x33, 0x00, 0x11, 0x22});
    expectSimpleResponse(out, 0x45, CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK);
    CHECK_EQ(countSpiTransfers(), 12);
    CHECK_EQ((int)spiMosi()[8], 0x20);  // poll used per-command 0x33
  }
}

TEST_CASE(legacy_selftimed_and_polling_termination_fallback) {
  // Host omits termination bits (mode=0x00): selfTimed=1 + polling=1 with
  // a legacy poll value auto-selects value polling (8 write + 4 poll = 12).
  {
    Session s = preparedIsp();
    LegacyCfg c;
    c.selfTimed = 1;
    c.polling = 1;
    c.flashPollVal1 = 0x5A;
    c.flashSize = 0x1000;
    loadLegacy(s, c, 0x50);
    s.STKP_address = 0;
    hosthal::setSpiFixedResponse(0x00);
    hosthal::clearEvents();
    std::vector<uint8_t> out = testutil::send(
        s, 0x51,
        {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0x00, 0x06, 0x40, 0x4C, 0x20,
         0x00, 0x00, 0x11, 0x22});
    expectSimpleResponse(out, 0x51, CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK);
    CHECK_EQ(countSpiTransfers(), 12);
    CHECK_EQ(countDelayMs(6), 0);
  }
  // selfTimed=0 leaves the omitted termination untouched: no poll/delay.
  {
    Session s = preparedIsp();
    LegacyCfg c;
    c.selfTimed = 0;
    c.flashPollVal1 = 0x5A;
    c.flashSize = 0x1000;
    loadLegacy(s, c, 0x52);
    s.STKP_address = 0;
    hosthal::setSpiFixedResponse(0x00);
    hosthal::clearEvents();
    std::vector<uint8_t> out = testutil::send(
        s, 0x53,
        {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0x00, 0x06, 0x40, 0x4C, 0x20,
         0x00, 0x00, 0x11, 0x22});
    expectSimpleResponse(out, 0x53, CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK);
    CHECK_EQ(countSpiTransfers(), 8);
    CHECK_EQ(countDelayMs(6), 0);
  }
  // selfTimed=1 + polling=0 -> no legacy poll value is usable: auto-selects
  // timed delay cmdDelay (6 ms) with no poll transfers.
  {
    Session s = preparedIsp();
    LegacyCfg c;
    c.selfTimed = 1;
    c.polling = 0;
    c.flashPollVal1 = 0x5A;
    c.flashSize = 0x1000;
    loadLegacy(s, c, 0x54);
    s.STKP_address = 0;
    hosthal::setSpiFixedResponse(0x00);
    hosthal::clearEvents();
    std::vector<uint8_t> out = testutil::send(
        s, 0x55,
        {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0x00, 0x06, 0x40, 0x4C, 0x20,
         0x00, 0x00, 0x11, 0x22});
    expectSimpleResponse(out, 0x55, CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK);
    CHECK_EQ(countSpiTransfers(), 8);
    CHECK_EQ(countDelayMs(6), 1);
  }
  // Per-command value polling with poll1=0 + legacy polling=0 degrades to
  // timed delay cmdDelay=7 instead of polling (no poll transfers).
  {
    Session s = preparedIsp();
    LegacyCfg c;
    c.polling = 0;
    c.flashPollVal1 = 0x5A;
    c.flashSize = 0x1000;
    loadLegacy(s, c, 0x56);
    s.STKP_address = 0;
    hosthal::setSpiFixedResponse(0x00);
    hosthal::clearEvents();
    std::vector<uint8_t> out = testutil::send(
        s, 0x57,
        {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0x04, 0x07, 0x40, 0x4C, 0x20,
         0x00, 0x00, 0x11, 0x22});
    expectSimpleResponse(out, 0x57, CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK);
    CHECK_EQ(countSpiTransfers(), 8);
    CHECK_EQ(countDelayMs(7), 1);
  }
}

TEST_CASE(legacy_size_page_fuse_lock_bounds) {
  Session s = preparedIsp();
  LegacyCfg c;
  c.flashSize = 0x20;     // 32 bytes -> word address 0x10 is the end
  c.eepromSize = 0x10;    // 16 bytes
  c.pageSize = 0x08;      // 8-byte flash page
  c.lockBytes = 0;        // no lock byte
  c.fuseBytes = 0;        // no fuse bytes
  loadLegacy(s, c, 0x60);

  // Flash read at word 0x10 size 2 crosses flashSize -> rejected, no pins.
  s.STKP_address = 0x10;
  expectIspFailedNoActivity(
      s, 0x61, {CMD_READ_FLASH_ISP, 0x00, 0x02, 0x20}, CMD_READ_FLASH_ISP);
  s.STKP_address = 0x0F;
  expectIspFailedNoActivity(
      s, 0x62, {CMD_READ_FLASH_ISP, 0x00, 0x04, 0x20}, CMD_READ_FLASH_ISP);
  // In-range flash read (word 0..1, 4 bytes) succeeds.
  s.STKP_address = 0x0;
  hosthal::setSpiFixedResponse(0x00);
  std::vector<uint8_t> out =
      testutil::send(s, 0x63, {CMD_READ_FLASH_ISP, 0x00, 0x04, 0x20});
  CHECK(testutil::frameIsValid(out));
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_FLASH_ISP, STATUS_CMD_OK, 0, 0,
                                       0, 0, STATUS_CMD_OK}));

  // Page-mode flash program > devicePageSize (10 > 8) rejected, no pins.
  s.STKP_address = 0;
  expectIspFailedNoActivity(
      s, 0x64,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x0A, 0x81, 0, 0x40, 0x4C, 0x20, 0, 0,
       1, 2, 3, 4, 5, 6, 7, 8, 9, 10},
      CMD_PROGRAM_FLASH_ISP);

  // EEPROM bounds: address 0x0F + 2 > 16 rejected; 0x0F + 1 allowed.
  s.STKP_address = 0x0F;
  expectIspFailedNoActivity(
      s, 0x65, {CMD_READ_EEPROM_ISP, 0x00, 0x02, 0xA0}, CMD_READ_EEPROM_ISP);
  hosthal::clearEvents();
  hosthal::setSpiFixedResponse(0x5A);
  out = testutil::send(s, 0x66, {CMD_READ_EEPROM_ISP, 0x00, 0x01, 0xA0});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_EEPROM_ISP, STATUS_CMD_OK,
                                       0x5A, STATUS_CMD_OK}));

  // fuseBytes=0 / lockBytes=0 reject fuse and lock operations, no pins.
  expectIspFailedNoActivity(
      s, 0x67, {CMD_PROGRAM_FUSE_ISP, 0xAC, 0xA0, 0, 0}, CMD_PROGRAM_FUSE_ISP);
  expectIspFailedNoActivity(
      s, 0x68, {CMD_READ_FUSE_ISP, 3, 0x50, 0x00, 0, 0}, CMD_READ_FUSE_ISP);
  expectIspFailedNoActivity(
      s, 0x69, {CMD_PROGRAM_LOCK_ISP, 0xAC, 0xE0, 0, 0},
      CMD_PROGRAM_LOCK_ISP);
  expectIspFailedNoActivity(
      s, 0x6A, {CMD_READ_LOCK_ISP, 3, 0x58, 0, 0, 0}, CMD_READ_LOCK_ISP);

  // Reload with fuse/lock bytes present and larger sizes: operations succeed.
  c.lockBytes = 1;
  c.fuseBytes = 2;
  c.flashSize = 0x40;
  c.pageSize = 0x10;
  loadLegacy(s, c, 0x6B);
  hosthal::setSpiFixedResponse(0x00);
  hosthal::clearEvents();
  out = testutil::send(s, 0x6C, {CMD_PROGRAM_FUSE_ISP, 0xAC, 0xA0, 0, 0});
  expectBody(out, 0x6C, {CMD_PROGRAM_FUSE_ISP, STATUS_CMD_OK, STATUS_CMD_OK});
  CHECK_EQ(countSpiTransfers(), 4);
  out = testutil::send(s, 0x6D, {CMD_PROGRAM_LOCK_ISP, 0xAC, 0xE0, 0, 0});
  expectBody(out, 0x6D, {CMD_PROGRAM_LOCK_ISP, STATUS_CMD_OK, STATUS_CMD_OK});
  s.STKP_address = 0;
  out = testutil::send(s, 0x6E,
                       {CMD_PROGRAM_FLASH_ISP, 0x00, 0x0A, 0x81, 0, 0x40,
                        0x4C, 0x20, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10});
  expectSimpleResponse(out, 0x6E, CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK);

  // ISP fuse index bounds decoded from the AVR ISP command bytes:
  // write low/high/extended = 0xAC 0xA0/0xA8/0xA4 (doc2467 Table 129;
  // 0xAC 0x80 is chip erase, not a fuse write); read low/high/extended =
  // 0x50 0x00 / 0x58 0x08 / 0x50 0x08. fuseBytes=1 allows only low.
  {
    Session isp = preparedIsp();
    LegacyCfg fc;
    fc.fuseBytes = 1;
    loadLegacy(isp, fc, 0x80);
    hosthal::setSpiFixedResponse(0x00);
    // Low fuse write/read succeed.
    hosthal::clearEvents();
    out = testutil::send(isp, 0x81,
                         {CMD_PROGRAM_FUSE_ISP, 0xAC, 0xA0, 0x00, 0xAA});
    expectBody(out, 0x81,
               {CMD_PROGRAM_FUSE_ISP, STATUS_CMD_OK, STATUS_CMD_OK});
    CHECK_EQ(countSpiTransfers(), 4);
    hosthal::clearEvents();
    out = testutil::send(isp, 0x82, {CMD_READ_FUSE_ISP, 3, 0x50, 0x00, 0, 0});
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{CMD_READ_FUSE_ISP, STATUS_CMD_OK,
                                         0x00, STATUS_CMD_OK}));
    // High and extended fuse writes reject before any pin/SPI activity.
    expectIspFailedNoActivity(
        isp, 0x83, {CMD_PROGRAM_FUSE_ISP, 0xAC, 0xA8, 0, 0xBB},
        CMD_PROGRAM_FUSE_ISP);
    expectIspFailedNoActivity(
        isp, 0x84, {CMD_PROGRAM_FUSE_ISP, 0xAC, 0xA4, 0, 0xCC},
        CMD_PROGRAM_FUSE_ISP);
    // Chip-erase-opcode (0xAC 0x80) is not a fuse write: rejected too.
    expectIspFailedNoActivity(
        isp, 0x85, {CMD_PROGRAM_FUSE_ISP, 0xAC, 0x80, 0, 0},
        CMD_PROGRAM_FUSE_ISP);
    // High and extended fuse reads reject before any pin/SPI activity.
    expectIspFailedNoActivity(
        isp, 0x86, {CMD_READ_FUSE_ISP, 3, 0x58, 0x08, 0, 0},
        CMD_READ_FUSE_ISP);
    expectIspFailedNoActivity(
        isp, 0x87, {CMD_READ_FUSE_ISP, 3, 0x50, 0x08, 0, 0},
        CMD_READ_FUSE_ISP);
    // fuseBytes=2 allows low + high, still rejects extended write/read.
    fc.fuseBytes = 2;
    loadLegacy(isp, fc, 0x88);
    hosthal::setSpiFixedResponse(0x00);
    hosthal::clearEvents();
    out = testutil::send(isp, 0x89,
                         {CMD_PROGRAM_FUSE_ISP, 0xAC, 0xA8, 0, 0xBB});
    expectBody(out, 0x89,
               {CMD_PROGRAM_FUSE_ISP, STATUS_CMD_OK, STATUS_CMD_OK});
    expectIspFailedNoActivity(
        isp, 0x8A, {CMD_PROGRAM_FUSE_ISP, 0xAC, 0xA4, 0, 0xCC},
        CMD_PROGRAM_FUSE_ISP);
    expectIspFailedNoActivity(
        isp, 0x8B, {CMD_READ_FUSE_ISP, 3, 0x50, 0x08, 0, 0},
        CMD_READ_FUSE_ISP);
  }

  // HVPP/HVSP fuse index bounds: fuseBytes=1 allows only index 0.
  {
    Session pp = hvpptest::preparedPp();
    LegacyCfg fc;
    fc.fuseBytes = 1;
    loadLegacy(pp, fc, 0x70);
    hosthal::clearEvents();
    out = testutil::send(pp, 0x71, {CMD_READ_FUSE_PP, 0});
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{CMD_READ_FUSE_PP, STATUS_CMD_OK, 0}));
    hosthal::clearEvents();
    out = testutil::send(pp, 0x72, {CMD_READ_FUSE_PP, 1});
    expectSimpleResponse(out, 0x72, CMD_READ_FUSE_PP, STATUS_CMD_FAILED);
    CHECK(!hasHardwareActivity());
  }
  {
    Session hs = fresh();
    hvsptest::enterHvsp(hs);
    LegacyCfg fc;
    fc.fuseBytes = 1;
    loadLegacy(hs, fc, 0x73);
    hosthal::clearEvents();
    out = testutil::send(hs, 0x74, {CMD_READ_FUSE_HVSP, 1});
    expectSimpleResponse(out, 0x74, CMD_READ_FUSE_HVSP, STATUS_CMD_FAILED);
    CHECK(!hasHardwareActivity());
  }
}
