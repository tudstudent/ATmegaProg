/*
  test_hvsp_attiny15.cpp
  ATtiny15L 16-pulse SCI clock mode tests (datasheet 1187H HVSP section,
  Table 26/Figure 31; avrdude t15 part sets latchcycles=16). Verifies mode
  selection from ENTER_PROGMODE_HVSP latchCycles, 16 SCI pulses per logical
  HVSP bit (176 per 11-bit transfer), 8th/9th edge data/SDO timing against the
  bit-level fake target, and memory/signature access in both modes.
*/

#include <vector>

#include "V2commands.h"
#include "config.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "targets/hvsp.h"
#include "test_runner.h"
#include "commands_test_utils.h"
#include "hvsp_test_utils.h"

using namespace hvsptest;
using cmdtest::expectSimpleResponse;
using cmdtest::fresh;

TEST_CASE(hvsp_attiny15_mode_selection_from_latch_cycles) {
  Session s = fresh();
  CHECK(!hvspAttiny15Mode(s));
  s.STKP_latchCycles = 1;
  CHECK(!hvspAttiny15Mode(s));
  s.STKP_latchCycles = 5;
  CHECK(!hvspAttiny15Mode(s));
  s.STKP_latchCycles = 15;
  CHECK(!hvspAttiny15Mode(s));
  s.STKP_latchCycles = 16;
  CHECK(hvspAttiny15Mode(s));
  s.STKP_latchCycles = 32;
  CHECK(hvspAttiny15Mode(s));
}

TEST_CASE(hvsp_attiny15_enter_sync_pulses_are_16_per_cycle) {
  Session s = fresh();
  s.currentMCUpackage = kHvspPackage;
  frontendInit();
  hosthal::clearEvents();

  // synchCycles=2, latchCycles=16 (the avrdude t15 HVSP ENTER values:
  // synchcycles inherited 6 and latchcycles=16; using 2 here to count).
  std::vector<uint8_t> out =
      testutil::send(s, 0x10, enterBody(0, 0, 2, 16, 0, 0, 0, 0));
  expectSimpleResponse(out, 0x10, CMD_ENTER_PROGMODE_HVSP, STATUS_CMD_OK);
  CHECK(hvspAttiny15Mode(s));
  CHECK_EQ((int)s.STKP_latchCycles, 16);
  CHECK_EQ(countPinEdges(kSciPin, true), 32);  // 2 logical cycles x 16 pulses
}

TEST_CASE(hvsp_attiny15_transfers_use_176_sci_pulses_and_read_memory) {
  Session s = fresh();
  s.currentMCUpackage = kHvspPackage;
  frontendInit();
  FakeHvspTarget target;
  target.setSciPulsesPerBit(16);
  target.setSignature(0, 0x1E);
  target.setSignature(1, 0x90);
  target.setSignature(2, 0x06);
  target.setFlashWord(0x0000, 0x12, 0x34);
  target.setFlashWord(0x0001, 0x56, 0x78);

  // ENTER with latchCycles=16 selects ATtiny15 mode; attach target after
  // entry so only data-transfer pulses are counted below.
  std::vector<uint8_t> out =
      testutil::send(s, 0x10, enterBody(0, 0, 0, 16, 0, 0, 0, 0));
  expectSimpleResponse(out, 0x10, CMD_ENTER_PROGMODE_HVSP, STATUS_CMD_OK);
  hosthal::clearEvents();
  target.attach();
  target.clearLog();

  // Read signature byte 1 (middle signature byte = 0x90).
  out = testutil::send(s, 0x11, {CMD_READ_SIGNATURE_HVSP, 1});
  CHECK(testutil::frameIsValid(out));
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_SIGNATURE_HVSP, STATUS_CMD_OK,
                                       0x90}));
  expectTransfers(target,
                  {x(0x08, 0x4C), x(0x01, 0x0C), x(0x00, 0x68), x(0x00, 0x6C)});
  CHECK_EQ(target.transferCount(), 4);
  CHECK_EQ(target.sciPulses(), 4 * 11 * 16);
  CHECK_EQ(target.framingErrors(), 0);

  // Program 2 flash words in page mode (mode 0x81: page+commit).
  s.STKP_address = 0x0000;
  target.clearLog();
  out = testutil::send(
      s, 0x12,
      {CMD_PROGRAM_FLASH_HVSP, 0x00, 0x04, 0x81, 0x00,
       0x11, 0x22, 0x33, 0x44});
  expectSimpleResponse(out, 0x12, CMD_PROGRAM_FLASH_HVSP, STATUS_CMD_OK);
  CHECK_EQ((int)target.flashByte(0), 0x11);
  CHECK_EQ((int)target.flashByte(1), 0x22);
  CHECK_EQ((int)target.flashByte(2), 0x33);
  CHECK_EQ((int)target.flashByte(3), 0x44);
  CHECK_EQ(target.sciPulses(), target.transferCount() * 11 * 16);
  CHECK_EQ(target.framingErrors(), 0);

  // Read 4 flash bytes back (word pairs high/low consistently decoded).
  s.STKP_address = 0x0000;
  target.clearLog();
  out = testutil::send(s, 0x13, {CMD_READ_FLASH_HVSP, 0x00, 0x04});
  CHECK(testutil::frameIsValid(out));
  CHECK_BYTES_EQ(
      testutil::frameBody(out),
      (std::vector<uint8_t>{CMD_READ_FLASH_HVSP, STATUS_CMD_OK,
                            0x11, 0x22, 0x33, 0x44, STATUS_CMD_OK}));
  CHECK_EQ(target.sciPulses(), target.transferCount() * 11 * 16);
  CHECK_EQ(target.framingErrors(), 0);

  // Read EEPROM/fuse path also decodes in 16-pulse mode.
  target.setEeprom(0x0002, 0xA5);
  s.STKP_address = 0x0002;
  target.clearLog();
  out = testutil::send(s, 0x14, {CMD_READ_EEPROM_HVSP, 0x00, 0x01});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_EEPROM_HVSP, STATUS_CMD_OK,
                                       0xA5, STATUS_CMD_OK}));
  CHECK_EQ(target.sciPulses(), target.transferCount() * 11 * 16);
  CHECK_EQ(target.framingErrors(), 0);
}

TEST_CASE(hvsp_generic_mode_keeps_11_pulses_per_transfer) {
  Session s = fresh();
  s.currentMCUpackage = kHvspPackage;
  frontendInit();
  FakeHvspTarget target;
  target.setSignature(1, 0x93);

  // latchCycles=1 (standard parts: avrdude t13/t24/t25...): 1 pulse per bit.
  std::vector<uint8_t> out =
      testutil::send(s, 0x10, enterBody(0, 0, 0, 1, 0, 0, 0, 0));
  expectSimpleResponse(out, 0x10, CMD_ENTER_PROGMODE_HVSP, STATUS_CMD_OK);
  CHECK(!hvspAttiny15Mode(s));
  hosthal::clearEvents();
  target.attach();
  target.clearLog();

  out = testutil::send(s, 0x11, {CMD_READ_SIGNATURE_HVSP, 1});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_SIGNATURE_HVSP, STATUS_CMD_OK,
                                       0x93}));
  CHECK_EQ(target.transferCount(), 4);
  CHECK_EQ(target.sciPulses(), 4 * 11);
  CHECK_EQ(target.framingErrors(), 0);
}
