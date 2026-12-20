/*
  test_hvsp_poll.cpp
  HVSP SDO readiness polling tests via the FakeHvspTarget read observer:
  ready immediate, busy -> ready, exact timeout, pollTimeout == 0 skip,
  CHIP_ERASE eraseTime delay vs poll precedence, per-word/per-byte polling,
  and SDO busy timeout on flash/EEPROM/fuse/lock programming.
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
#include "hvsp_test_utils.h"

using namespace hvsptest;
using cmdtest::expectSimpleResponse;
using cmdtest::fresh;

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

TEST_CASE(hvsp_poll_chip_erase_ready_busy_timeout_and_skip) {
  // Ready immediately: one SDO read, no 10 us poll delays.
  {
    Session s = fresh();
    FakeHvspTarget target;
    enterHvsp(s, &target);
    target.clearLog();
    std::vector<uint8_t> out =
        testutil::send(s, 0x50, {CMD_CHIP_ERASE_HVSP, 1, 0});
    expectSimpleResponse(out, 0x50, CMD_CHIP_ERASE_HVSP, STATUS_CMD_OK);
    CHECK_EQ(target.busyTriggers(), 1);
    CHECK_EQ(target.pollReads(), 1);
    CHECK_EQ(countDelayUs(10), 0);
  }

  // Busy for two polls, then ready: 3 reads, 2 x 10 us delays.
  {
    Session s = fresh();
    FakeHvspTarget target;
    enterHvsp(s, &target);
    target.setBusyPolls(2);
    target.clearLog();
    std::vector<uint8_t> out =
        testutil::send(s, 0x51, {CMD_CHIP_ERASE_HVSP, 5, 0});
    expectSimpleResponse(out, 0x51, CMD_CHIP_ERASE_HVSP, STATUS_CMD_OK);
    CHECK_EQ(target.pollReads(), 3);
    CHECK_EQ(countDelayUs(10), 2);
    CHECK_EQ(target.busyTriggers(), 1);
  }

  // Stuck busy with pollTimeout=2 ms: exact timeout after 200 x 10 us
  // delays (201 reads: t=0..2000 us, final read at t=2000 sees low/timeout).
  {
    Session s = fresh();
    FakeHvspTarget target;
    enterHvsp(s, &target);
    target.setBusyForever(true);
    target.clearLog();
    std::vector<uint8_t> out =
        testutil::send(s, 0x52, {CMD_CHIP_ERASE_HVSP, 2, 0});
    expectSimpleResponse(out, 0x52, CMD_CHIP_ERASE_HVSP,
                         STATUS_RDY_BSY_TOUT);
    CHECK_EQ((int)s.STKError, CMD_CHIP_ERASE_HVSP);
    CHECK_EQ(target.pollReads(), 201);
    CHECK_EQ(countDelayUs(10), 200);
  }

  // pollTimeout == 0: no polling even when SDO is stuck low; eraseTime=0
  // returns OK without delays.
  {
    Session s = fresh();
    FakeHvspTarget target;
    enterHvsp(s, &target);
    target.setBusyForever(true);
    target.clearLog();
    std::vector<uint8_t> out =
        testutil::send(s, 0x53, {CMD_CHIP_ERASE_HVSP, 0, 0});
    expectSimpleResponse(out, 0x53, CMD_CHIP_ERASE_HVSP, STATUS_CMD_OK);
    CHECK_EQ(target.pollReads(), 0);
    CHECK_EQ(countDelayUs(10), 0);
    CHECK_EQ(countDelayMs(), 0);
  }

  // pollTimeout == 0 with eraseTime=3: delay eraseTime ms instead of poll.
  {
    Session s = fresh();
    FakeHvspTarget target;
    enterHvsp(s, &target);
    target.setBusyForever(true);
    target.clearLog();
    std::vector<uint8_t> out = testutil::send(
        s, 0x54, {CMD_CHIP_ERASE_HVSP, 0, 3});
    expectSimpleResponse(out, 0x54, CMD_CHIP_ERASE_HVSP, STATUS_CMD_OK);
    CHECK_EQ(target.pollReads(), 0);
    CHECK(findDelayMs(3) >= 0);
    CHECK_EQ(countDelayUs(10), 0);
  }

  // pollTimeout nonzero takes precedence over eraseTime (no eraseTime delay).
  {
    Session s = fresh();
    FakeHvspTarget target;
    enterHvsp(s, &target);
    target.clearLog();
    std::vector<uint8_t> out = testutil::send(
        s, 0x55, {CMD_CHIP_ERASE_HVSP, 1, 5});
    expectSimpleResponse(out, 0x55, CMD_CHIP_ERASE_HVSP, STATUS_CMD_OK);
    CHECK_EQ(target.pollReads(), 1);
    CHECK_EQ(findDelayMs(5), -1);
  }
}

TEST_CASE(hvsp_poll_all_program_commands_timeout) {
  const std::vector<std::vector<uint8_t> > cases = {
      {CMD_PROGRAM_FLASH_HVSP, 0x00, 0x02, 0x81, 0x01, 0xAA, 0x55},
      {CMD_PROGRAM_EEPROM_HVSP, 0x00, 0x01, 0x00, 0x01, 0xAA},
      {CMD_PROGRAM_FUSE_HVSP, 0x00, 0xE2, 0x01},
      {CMD_PROGRAM_LOCK_HVSP, 0x00, 0xFC, 0x01},
  };
  uint8_t seq = 0x60;
  for (size_t i = 0; i < cases.size(); i++) {
    Session s = fresh();
    FakeHvspTarget target;
    enterHvsp(s, &target);
    target.setBusyForever(true);
    target.clearLog();
    expectRdyTout(s, seq++, cases[i]);
    CHECK_EQ(target.busyTriggers(), 1);
    CHECK_EQ(target.pollReads(), 101);  // pollTimeout=1 ms -> 101 reads
    CHECK_EQ(countDelayUs(10), 100);
  }
}

TEST_CASE(hvsp_poll_per_word_and_per_byte_with_busy_ready) {
  // Word-mode flash: each of two words triggers busy + one 10 us wait.
  {
    Session s = fresh();
    FakeHvspTarget target;
    enterHvsp(s, &target);
    target.setBusyPolls(1);
    target.clearLog();
    std::vector<uint8_t> out = testutil::send(
        s, 0x70,
        {CMD_PROGRAM_FLASH_HVSP, 0x00, 0x04, 0x00, 0x05,
         0xAA, 0x55, 0x66, 0x77});
    expectSimpleResponse(out, 0x70, CMD_PROGRAM_FLASH_HVSP, STATUS_CMD_OK);
    CHECK_EQ(target.flashWordWrites(), 2);
    CHECK_EQ(target.busyTriggers(), 2);
    CHECK_EQ(target.pollReads(), 4);  // 2 reads (busy+ready) per word
    CHECK_EQ(countDelayUs(10), 2);
  }

  // EEPROM byte mode: two bytes each trigger busy + one 10 us wait.
  {
    Session s = fresh();
    FakeHvspTarget target;
    enterHvsp(s, &target);
    target.setBusyPolls(1);
    target.clearLog();
    std::vector<uint8_t> out = testutil::send(
        s, 0x72,
        {CMD_PROGRAM_EEPROM_HVSP, 0x00, 0x02, 0x00, 0x05, 0xC3, 0xD4});
    expectSimpleResponse(out, 0x72, CMD_PROGRAM_EEPROM_HVSP, STATUS_CMD_OK);
    CHECK_EQ(target.eepromByteWrites(), 2);
    CHECK_EQ(target.busyTriggers(), 2);
    CHECK_EQ(target.pollReads(), 4);
    CHECK_EQ(countDelayUs(10), 2);
  }

  // Page-mode flash commit polls once after all words loaded.
  {
    Session s = fresh();
    FakeHvspTarget target;
    enterHvsp(s, &target);
    target.setBusyPolls(1);
    target.clearLog();
    std::vector<uint8_t> out = testutil::send(
        s, 0x74,
        {CMD_PROGRAM_FLASH_HVSP, 0x00, 0x02, 0x81, 0x05, 0x11, 0x22});
    expectSimpleResponse(out, 0x74, CMD_PROGRAM_FLASH_HVSP, STATUS_CMD_OK);
    CHECK_EQ(target.flashPageWrites(), 1);
    CHECK_EQ(target.busyTriggers(), 1);
    CHECK_EQ(target.pollReads(), 2);
    CHECK_EQ(countDelayUs(10), 1);
  }
}

TEST_CASE(hvsp_double_transfer_bit_order_and_framing) {
  Session s = fresh();
  FakeHvspTarget target;
  enterHvsp(s, &target);
  target.setSignature(0, 0x81);
  target.setSignature(1, 0x01);
  target.setSignature(2, 0x80);
  target.setOsccal(0x80);
  target.setFuse(0, 0x81);
  target.setFuse(1, 0x01);
  target.setFuse(2, 0x80);
  target.clearLog();

  // Non-symmetric byte patterns verify MSB-first SDO shift order.
  std::vector<uint8_t> out =
      testutil::send(s, 0x80, {CMD_READ_SIGNATURE_HVSP, 0});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_SIGNATURE_HVSP,
                                       STATUS_CMD_OK, 0x81}));
  out = testutil::send(s, 0x81, {CMD_READ_SIGNATURE_HVSP, 1});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_SIGNATURE_HVSP,
                                       STATUS_CMD_OK, 0x01}));
  out = testutil::send(s, 0x82, {CMD_READ_SIGNATURE_HVSP, 2});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_SIGNATURE_HVSP,
                                       STATUS_CMD_OK, 0x80}));
  out = testutil::send(s, 0x83, {CMD_READ_OSCCAL_HVSP});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_OSCCAL_HVSP,
                                       STATUS_CMD_OK, 0x80}));
  out = testutil::send(s, 0x84, {CMD_READ_FUSE_HVSP, 0});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_FUSE_HVSP,
                                       STATUS_CMD_OK, 0x81}));
  // Every transfer used leading 0 + 8 bits + two 0 stop bits.
  CHECK_EQ(target.framingErrors(), 0);
  CHECK_EQ(target.transferCount(), 19);
}

#endif  // SHIELD
