/*
  test_hvpp_program_sequences.cpp
  HVPP bus-cycle sequencing tests: flash/EEPROM programming (start-address
  commit, explicit byte selects, unconditional loadCommand(0x00), timeouts),
  fuse/lock BS1/BS2 mapping tables (ATmega64A datasheet) and BS restore,
  OE settle delay, signature/OSCCAL reads.

  Authoritative fuse BS table (ATmega64A datasheet):
    Write Fuse: Low BS2=0,BS1=0 | High BS2=0,BS1=1 | Extended BS2=1,BS1=0
    Read Fuse/Lock: Low(0) BS2=0,BS1=0 | Lock BS2=0,BS1=1 |
                    Extended(2) BS2=1,BS1=0 | High(1) BS2=1,BS1=1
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
#include "hvpp_test_utils.h"

using namespace hvpptest;
using cmdtest::expectSimpleResponse;
using cmdtest::fresh;
using cmdtest::hasHardwareActivity;

TEST_CASE(hvpp_program_flash_uses_start_address_and_always_leaves_mode) {
  Session s = preparedPp(true);
  std::vector<uint8_t> out =
      testutil::send(s, 0xA0, {CMD_LOAD_ADDRESS, 0x00, 0x00, 0x01, 0xF0});
  expectSimpleResponse(out, 0xA0, CMD_LOAD_ADDRESS, STATUS_CMD_OK);
  hosthal::clearEvents();

  // 2 words, page mode + commit (0x81, no last-page bit 0x40), poll 5 ms.
  out = testutil::send(s, 0xA1, {CMD_PROGRAM_FLASH_PP, 0x00, 0x04, 0x81, 5,
                                 0x11, 0x22, 0x33, 0x44});
  expectSimpleResponse(out, 0xA1, CMD_PROGRAM_FLASH_PP, STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0x1F2);  // += size/2 (2 words)

  int wrLow = findPinWrite(kLpWr, false);
  int wrHigh = findPinWrite(kLpWr, true, wrLow + 1);
  CHECK(wrLow >= 0);
  CHECK(wrHigh > wrLow);
  // Pulse width 0: two 1 us delays between WR low and high (the apply settle
  // after kCommitData and the commit pulse delay itself), no ms delay.
  const std::vector<hosthal::Event>& ev = hosthal::events();
  int pulseUs1 = 0;
  bool pulseMs = false;
  for (size_t i = (size_t)wrLow + 1; i < (size_t)wrHigh && i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayUs && ev[i].a == 1) pulseUs1++;
    if (ev[i].type == hosthal::EventType::DelayMs) pulseMs = true;
  }
  CHECK_EQ(pulseUs1, 2);
  CHECK(!pulseMs);
  // XTAL ops before commit: command 0x10, word0 addr/data lo/hi,
  // word1 addr/data lo/hi, then high-address load using START address >> 8.
  std::vector<int> ops = xtalRises(0, (size_t)wrLow);
  CHECK_EQ((size_t)ops.size(), (size_t)8);
  if (ops.size() == 8) {
    CHECK(isCommand(decodeXtalOp(ops[0]), 0x10));
    CHECK(isAddress(decodeXtalOp(ops[1]), 0xF0, false));
    CHECK(isData(decodeXtalOp(ops[2]), 0x11, false));
    CHECK(isData(decodeXtalOp(ops[3]), 0x22, true));
    CHECK(isAddress(decodeXtalOp(ops[4]), 0xF1, false));
    CHECK(isData(decodeXtalOp(ops[5]), 0x33, false));
    CHECK(isData(decodeXtalOp(ops[6]), 0x44, true));
    // Commit high byte is startAddress>>8 == 0x01, NOT post-increment 0x02.
    CHECK(isAddress(decodeXtalOp(ops[7]), 0x01, true));
    CHECK_EQ((int)decodeXtalOp(ops[7]).data, 0x01);
  }
  // Explicit BS2 low after the page-load phase, before commit.
  int lastPagelHigh = findLastPinEdge(kLpPagel, true);
  int bs2Low = findPinWrite(kLpBs2, false, (size_t)(lastPagelHigh + 1),
                            (size_t)wrLow);
  CHECK(bs2Low > lastPagelHigh);
  CHECK(bs2Low < wrLow);
  // loadCommand(0x00) is sent unconditionally at the end (after WR high),
  // even though mode bit 0x40 was clear.
  std::vector<int> allOps = xtalRises();
  CHECK_EQ(allOps.size(), ops.size() + 1);
  if (!allOps.empty()) {
    XtalOp last = decodeXtalOp(allOps.back());
    CHECK(allOps.back() > wrHigh);
    CHECK(isCommand(last, 0x00));
    CHECK_EQ((int)last.bs1, 0);
    CHECK_EQ((int)last.bs2, 0);
  }
}

TEST_CASE(hvpp_program_flash_word_mode_attiny28_sequence) {
  // ATtiny28 (page_size 2, avrdude mode 0xC0: word mode + commit):
  // CMD_PROGRAM_FLASH_PP bit0=0 uses byte/word programming: command 0x10,
  // load address high once per 256-word page, then per word load low address,
  // data low -> WR pulse BS=0, data high -> WR pulse BS=1 (ATtiny28 datasheet
  // "Programming the Flash"). Start at 0x1FE with 3 words to cross the
  // 256-word boundary and verify the high address is reloaded.
  Session s = preparedPp(true);
  CHECK(testutil::send(s, 0xD0, {CMD_LOAD_ADDRESS, 0x00, 0x00, 0x01, 0xFE}).size() > 0);
  hosthal::clearEvents();

  std::vector<uint8_t> out = testutil::send(
      s, 0xD1,
      {CMD_PROGRAM_FLASH_PP, 0x00, 0x06, 0xC0, 5,
       0x11, 0x22, 0x33, 0x44, 0x55, 0x66});
  expectSimpleResponse(out, 0xD1, CMD_PROGRAM_FLASH_PP, STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0x201);  // += 3 words
  // Three words x two byte writes = six WR pulses.
  CHECK_EQ(countPinEdges(kLpWr, false, true), 6);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  // Collect WR falling edges and check BS1 alternates low/high per word.
  std::vector<int> wrFalls;
  bool prevWr = true;
  for (size_t i = 0; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::PortWrite &&
        ev[i].a == logicalPin(kLpWr).port) {
      const bool cur = (ev[i].b & logicalPin(kLpWr).mask) != 0;
      if (prevWr && !cur) wrFalls.push_back((int)i);
      prevWr = cur;
    }
  }
  CHECK_EQ((size_t)wrFalls.size(), (size_t)6);
  if (wrFalls.size() == 6) {
    CHECK(!levelAt(wrFalls[0], kLpBs1));  // word0 low byte, BS=0
    CHECK(levelAt(wrFalls[1], kLpBs1));   // word0 high byte, BS=1
    CHECK(!levelAt(wrFalls[2], kLpBs1));
    CHECK(levelAt(wrFalls[3], kLpBs1));
    CHECK(!levelAt(wrFalls[4], kLpBs1));
    CHECK(levelAt(wrFalls[5], kLpBs1));
  }
  // XTAL bus ops: cmd 0x10, addr hi 0x01, then for each word addr lo +
  // data lo + data hi, with addr hi 0x02 reloaded before word 0x200, and
  // final cmd 0x00. Total 1 + 1 + 3*3 + 1 + 1 = 13.
  std::vector<int> ops = xtalRises();
  CHECK_EQ((size_t)ops.size(), (size_t)13);
  if (ops.size() == 13) {
    CHECK(isCommand(decodeXtalOp(ops[0]), 0x10));
    CHECK(isAddress(decodeXtalOp(ops[1]), 0x01, true));
    CHECK(isAddress(decodeXtalOp(ops[2]), 0xFE, false));
    CHECK(isData(decodeXtalOp(ops[3]), 0x11, false));
    CHECK(isData(decodeXtalOp(ops[4]), 0x22, true));
    CHECK(isAddress(decodeXtalOp(ops[5]), 0xFF, false));
    CHECK(isData(decodeXtalOp(ops[6]), 0x33, false));
    CHECK(isData(decodeXtalOp(ops[7]), 0x44, true));
    CHECK(isAddress(decodeXtalOp(ops[8]), 0x02, true));   // page boundary
    CHECK(isAddress(decodeXtalOp(ops[9]), 0x00, false));
    CHECK(isData(decodeXtalOp(ops[10]), 0x55, false));
    CHECK(isData(decodeXtalOp(ops[11]), 0x66, true));
    CHECK(isCommand(decodeXtalOp(ops[12]), 0x00));
  }
  // Word mode can also time out on RDY; it still exits flash mode.
  Session s2 = preparedPp(true);
  CHECK(testutil::send(s2, 0xD2, {CMD_LOAD_ADDRESS, 0x00, 0x00, 0x02, 0x00}).size() > 0);
  driveRdy(false);
  hosthal::clearEvents();
  out = testutil::send(s2, 0xD3,
                       {CMD_PROGRAM_FLASH_PP, 0x00, 0x02, 0xC0, 1, 0xAA, 0xBB});
  expectSimpleResponse(out, 0xD3, CMD_PROGRAM_FLASH_PP, STATUS_RDY_BSY_TOUT);
  CHECK_EQ((int)s2.STKError, CMD_PROGRAM_FLASH_PP);
  CHECK_EQ(s2.STKP_address, (uint32_t)0x201);
  std::vector<int> tOps = xtalRises();
  CHECK(!tOps.empty());
  if (!tOps.empty()) CHECK(isCommand(decodeXtalOp(tOps.back()), 0x00));
}

TEST_CASE(hvpp_program_flash_last_page_and_timeout_still_leave_mode) {
  Session s = preparedPp(true);
  CHECK(testutil::send(s, 0xB0, {CMD_LOAD_ADDRESS, 0x00, 0x00, 0x02, 0x00}).size() > 0);
  hosthal::clearEvents();
  // mode 0x41: page load + last-page hint, no commit.
  std::vector<uint8_t> out =
      testutil::send(s, 0xB1, {CMD_PROGRAM_FLASH_PP, 0x00, 0x02, 0x41, 5, 0xA1, 0xB2});
  expectSimpleResponse(out, 0xB1, CMD_PROGRAM_FLASH_PP, STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0x201);
  CHECK_EQ(findPinWrite(kLpWr, false), -1);  // no commit pulse
  std::vector<int> ops = xtalRises();
  CHECK_EQ((size_t)ops.size(), (size_t)5);  // cmd 0x10 + addr/lo/hi + cmd 0x00
  if (!ops.empty()) CHECK(isCommand(decodeXtalOp(ops.back()), 0x00));

  // Commit timeout: RDY low, pollTimeout 1 ms -> RDY_BSY_TOUT but still exits
  // flash programming mode with loadCommand(0x00).
  driveRdy(false);
  hosthal::clearEvents();
  uint64_t t0 = hosthal::nowUs();
  out = testutil::send(s, 0xB2, {CMD_PROGRAM_FLASH_PP, 0x00, 0x02, 0x81, 1, 0x5A, 0xA5});
  expectSimpleResponse(out, 0xB2, CMD_PROGRAM_FLASH_PP, STATUS_RDY_BSY_TOUT);
  CHECK_EQ((int)s.STKError, CMD_PROGRAM_FLASH_PP);
  CHECK_EQ(s.STKP_address, (uint32_t)0x202);  // still incremented by 1 word
  int delay10 = 0;
  for (const hosthal::DelayEvent& d : hosthal::delayEvents()) {
    if (!d.is_ms && d.value == 10) delay10++;
  }
  CHECK_EQ(delay10, 100);  // exactly 1 ms
  (void)t0;
  std::vector<int> timeoutOps = xtalRises();
  CHECK(!timeoutOps.empty());
  if (!timeoutOps.empty()) CHECK(isCommand(decodeXtalOp(timeoutOps.back()), 0x00));
}

TEST_CASE(hvpp_program_eeprom_traces_and_mode_tolerance) {
  Session s = preparedPp(true);
  CHECK(testutil::send(s, 0xC0, {CMD_LOAD_ADDRESS, 0x00, 0x00, 0x00, 0x20}).size() > 0);
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0xC1, {CMD_PROGRAM_EEPROM_PP, 0x00, 0x02, 0x81, 5, 0x5A, 0xA5});
  expectSimpleResponse(out, 0xC1, CMD_PROGRAM_EEPROM_PP, STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0x22);  // incremented per byte
  int wrLow = findPinWrite(kLpWr, false);
  CHECK(wrLow >= 0);
  int wrHigh = findPinWrite(kLpWr, true, wrLow + 1);
  CHECK(wrHigh > wrLow);
  std::vector<int> ops = xtalRises(0, (size_t)wrLow);
  // cmd 0x11, high addr, (low addr, data) x2
  CHECK_EQ((size_t)ops.size(), (size_t)6);
  if (ops.size() == 6) {
    CHECK(isCommand(decodeXtalOp(ops[0]), 0x11));
    CHECK(isAddress(decodeXtalOp(ops[1]), 0x00, true));
    CHECK(isAddress(decodeXtalOp(ops[2]), 0x20, false));
    CHECK(isData(decodeXtalOp(ops[3]), 0x5A, false));
    CHECK(isAddress(decodeXtalOp(ops[4]), 0x21, false));
    CHECK(isData(decodeXtalOp(ops[5]), 0xA5, false));
  }
  CHECK_EQ(countPinEdges(kLpPagel, true), 2);
  // Explicit BS2 low and BS1 low after page load, before commit WR pulse.
  int lastPagelHigh = findLastPinEdge(kLpPagel, true);
  int bs2Low = findPinWrite(kLpBs2, false, (size_t)(lastPagelHigh + 1),
                            (size_t)wrLow);
  int bs1Low = findPinWrite(kLpBs1, false, (size_t)(lastPagelHigh + 1),
                            (size_t)wrLow);
  CHECK(bs2Low > lastPagelHigh && bs2Low < wrLow);
  CHECK(bs1Low > lastPagelHigh && bs1Low < wrLow);
  // Always loadCommand(0x00) after operation (mode bit 0x40 not set).
  std::vector<int> allOps = xtalRises();
  CHECK_EQ(allOps.size(), ops.size() + 1);
  if (!allOps.empty()) {
    CHECK(allOps.back() > wrHigh);
    CHECK(isCommand(decodeXtalOp(allOps.back()), 0x00));
  }

  // Host sends 0xC0 (commit bit set, page-load bit clear): tolerated.
  s = preparedPp(true);
  CHECK(testutil::send(s, 0xC2, {CMD_LOAD_ADDRESS, 0x00, 0x00, 0x00, 0x40}).size() > 0);
  hosthal::clearEvents();
  out = testutil::send(s, 0xC3, {CMD_PROGRAM_EEPROM_PP, 0x00, 0x02, 0xC0, 5, 0x11, 0x22});
  expectSimpleResponse(out, 0xC3, CMD_PROGRAM_EEPROM_PP, STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0x42);
  CHECK_EQ(countPinEdges(kLpPagel, true), 2);
  CHECK(findPinWrite(kLpWr, false) >= 0);
  std::vector<int> opsC0 = xtalRises();
  CHECK(!opsC0.empty());
  if (!opsC0.empty()) CHECK(isCommand(decodeXtalOp(opsC0.back()), 0x00));

  // Load-only mode 0x01: no WR pulse, but still exits programming mode.
  s = preparedPp(true);
  hosthal::clearEvents();
  out = testutil::send(s, 0xC4, {CMD_PROGRAM_EEPROM_PP, 0x00, 0x01, 0x01, 5, 0x77});
  expectSimpleResponse(out, 0xC4, CMD_PROGRAM_EEPROM_PP, STATUS_CMD_OK);
  CHECK_EQ(findPinWrite(kLpWr, false), -1);
  std::vector<int> opsLoadOnly = xtalRises();
  CHECK(!opsLoadOnly.empty());
  if (!opsLoadOnly.empty()) CHECK(isCommand(decodeXtalOp(opsLoadOnly.back()), 0x00));

  // Commit timeout: RDY low, poll 1 ms -> RDY_BSY_TOUT, still leaves mode.
  s = preparedPp(true);
  driveRdy(false);
  hosthal::clearEvents();
  out = testutil::send(s, 0xD0, {CMD_PROGRAM_EEPROM_PP, 0x00, 0x01, 0x80, 1, 0x99});
  expectSimpleResponse(out, 0xD0, CMD_PROGRAM_EEPROM_PP, STATUS_RDY_BSY_TOUT);
  CHECK_EQ((int)s.STKError, CMD_PROGRAM_EEPROM_PP);
  CHECK_EQ(s.STKP_address, (uint32_t)0x01);
  int delay10 = 0;
  for (const hosthal::DelayEvent& d : hosthal::delayEvents()) {
    if (!d.is_ms && d.value == 10) delay10++;
  }
  CHECK_EQ(delay10, 100);
  std::vector<int> opsTimeout = xtalRises();
  CHECK(!opsTimeout.empty());
  if (!opsTimeout.empty()) CHECK(isCommand(decodeXtalOp(opsTimeout.back()), 0x00));
}

TEST_CASE(hvpp_fuse_program_bs_table_and_restore) {
  // Write fuse: index 0 Low BS2=0,BS1=0; 1 High BS2=0,BS1=1; 2 Ext BS2=1,BS1=0.
  const bool expBs2[3] = {false, false, true};
  const bool expBs1[3] = {false, true, false};
  for (uint8_t fuse = 0; fuse < 3; fuse++) {
    Session s = preparedPp(true);
    hosthal::clearEvents();
    std::vector<uint8_t> out =
        testutil::send(s, 0xE0 + fuse, {CMD_PROGRAM_FUSE_PP, fuse, 0xA5, 0, 5});
    expectSimpleResponse(out, 0xE0 + fuse, CMD_PROGRAM_FUSE_PP, STATUS_CMD_OK);

    int wrLow = findPinWrite(kLpWr, false);
    int wrHigh = findPinWrite(kLpWr, true, wrLow + 1);
    CHECK(wrLow >= 0);
    CHECK(wrHigh > wrLow);
    CHECK_EQ((int)levelAt(wrLow, kLpBs1), (int)expBs1[fuse]);
    CHECK_EQ((int)levelAt(wrLow, kLpBs2), (int)expBs2[fuse]);
    // Strobe-safe WR release keeps the committed BS levels stable through
    // WR high (tWLBX hold) before kDone restores BS1=0/BS2=0.
    CHECK_EQ((int)levelAt(wrHigh + 1, kLpBs1), (int)expBs1[fuse]);
    CHECK_EQ((int)levelAt(wrHigh + 1, kLpBs2), (int)expBs2[fuse]);
    if (expBs1[fuse]) {
      CHECK(findPinWrite(kLpBs1, false, (size_t)(wrHigh + 1)) > wrHigh);
    }
    if (expBs2[fuse]) {
      CHECK(findPinWrite(kLpBs2, false, (size_t)(wrHigh + 1)) > wrHigh);
    }
    CHECK_EQ((int)levelAt((int)hosthal::events().size(), kLpBs1), 0);
    CHECK_EQ((int)levelAt((int)hosthal::events().size(), kLpBs2), 0);
    // Fuse data byte loaded and command 0x40 issued.
    std::vector<int> ops = xtalRises(0, (size_t)wrLow);
    CHECK_EQ((size_t)ops.size(), (size_t)2);
    if (ops.size() == 2) {
      CHECK(isCommand(decodeXtalOp(ops[0]), 0x40));
      CHECK(isData(decodeXtalOp(ops[1]), 0xA5, false));
    }
  }

  // Nonzero pulse width -> DelayMs(pulse) between WR low/high.
  Session s = preparedPp(true);
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0xE4, {CMD_PROGRAM_FUSE_PP, 0, 0xE2, 4, 5});
  expectSimpleResponse(out, 0xE4, CMD_PROGRAM_FUSE_PP, STATUS_CMD_OK);
  int wrLow = findPinWrite(kLpWr, false);
  int wrHigh = findPinWrite(kLpWr, true, wrLow + 1);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  CHECK(wrLow >= 0);
  CHECK(wrHigh > wrLow);
  bool sawPulseMs = false;
  for (size_t i = (size_t)wrLow + 1; i < (size_t)wrHigh && i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayMs && ev[i].a == 4) sawPulseMs = true;
  }
  CHECK(sawPulseMs);
}

TEST_CASE(hvpp_fuse_read_bs_table_and_oe_settle) {
  // Read fuse: index 0 Low BS2=0,BS1=0; 1 High BS2=1,BS1=1; 2 Ext BS2=1,BS1=0.
  const bool expBs2[3] = {false, true, true};
  const bool expBs1[3] = {false, true, false};
  const uint8_t values[3] = {0x5A, 0xA5, 0x3C};
  for (uint8_t fuse = 0; fuse < 3; fuse++) {
    Session s = preparedPp(true);
    driveDataBus(values[fuse]);
    hosthal::clearEvents();
    std::vector<uint8_t> out = testutil::send(s, 0xF0 + fuse, {CMD_READ_FUSE_PP, fuse});
    CHECK(testutil::frameIsValid(out));
    CHECK_EQ((int)testutil::frameSeq(out), (int)(0xF0 + fuse));
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{CMD_READ_FUSE_PP, STATUS_CMD_OK, values[fuse]}));
    int oeLow = findPinWrite(kLpOe, false);
    int oeHigh = findPinWrite(kLpOe, true, oeLow + 1);
    CHECK(oeLow >= 0);
    CHECK(oeHigh > oeLow);
    CHECK_EQ((int)levelAt(oeLow, kLpBs1), (int)expBs1[fuse]);
    CHECK_EQ((int)levelAt(oeLow, kLpBs2), (int)expBs2[fuse]);
    // OE settle delay (1 us) between OE low and data sample/OE high.
    bool settle = false;
    const std::vector<hosthal::Event>& ev = hosthal::events();
    for (int i = oeLow + 1; i < oeHigh; i++) {
      if (ev[i].type == hosthal::EventType::DelayUs && ev[i].a == 1) settle = true;
    }
    CHECK(settle);
  }
}

TEST_CASE(hvpp_lock_program_and_read_bs_levels) {
  Session s = preparedPp(true);
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0x60, {CMD_PROGRAM_LOCK_PP, 0, 0xFC, 0, 5});
  expectSimpleResponse(out, 0x60, CMD_PROGRAM_LOCK_PP, STATUS_CMD_OK);
  int wrLow = findPinWrite(kLpWr, false);
  int wrHigh = findPinWrite(kLpWr, true, wrLow + 1);
  CHECK(wrLow >= 0);
  CHECK(wrHigh > wrLow);
  // Lock write: explicit BS1=0, BS2=0 before WR commit.
  CHECK_EQ((int)levelAt(wrLow, kLpBs1), 0);
  CHECK_EQ((int)levelAt(wrLow, kLpBs2), 0);
  int lastXtalBefore = -1;
  for (int idx : xtalRises(0, (size_t)wrLow)) lastXtalBefore = idx;
  CHECK(lastXtalBefore >= 0);
  // Load command 0x20 then data 0xFC.
  std::vector<int> ops = xtalRises(0, (size_t)wrLow);
  CHECK_EQ((size_t)ops.size(), (size_t)2);
  if (ops.size() == 2) {
    CHECK(isCommand(decodeXtalOp(ops[0]), 0x20));
    CHECK(isData(decodeXtalOp(ops[1]), 0xFC, false));
  }
  int bs1Low = findPinWrite(kLpBs1, false, (size_t)(lastXtalBefore + 1), (size_t)wrLow);
  int bs2Low = findPinWrite(kLpBs2, false, (size_t)(lastXtalBefore + 1), (size_t)wrLow);
  CHECK(bs1Low > lastXtalBefore && bs1Low < wrLow);
  CHECK(bs2Low > lastXtalBefore && bs2Low < wrLow);

  // Lock read: BS2=0, BS1=1 at OE low.
  s = preparedPp(true);
  driveDataBus(0x3F);
  hosthal::clearEvents();
  out = testutil::send(s, 0x61, {CMD_READ_LOCK_PP, 0});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_LOCK_PP, STATUS_CMD_OK, 0x3F}));
  int oeLow = findPinWrite(kLpOe, false);
  CHECK(oeLow >= 0);
  CHECK_EQ((int)levelAt(oeLow, kLpBs2), 0);
  CHECK_EQ((int)levelAt(oeLow, kLpBs1), 1);

  // Lock program pulse width -> DelayMs(3).
  s = preparedPp(true);
  hosthal::clearEvents();
  out = testutil::send(s, 0x62, {CMD_PROGRAM_LOCK_PP, 0, 0xFE, 3, 5});
  expectSimpleResponse(out, 0x62, CMD_PROGRAM_LOCK_PP, STATUS_CMD_OK);
  wrLow = findPinWrite(kLpWr, false);
  wrHigh = findPinWrite(kLpWr, true, wrLow + 1);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  CHECK(wrLow >= 0);
  CHECK(wrHigh > wrLow);
  bool sawPulseMs = false;
  for (size_t i = (size_t)wrLow + 1; i < (size_t)wrHigh && i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayMs && ev[i].a == 3) sawPulseMs = true;
  }
  CHECK(sawPulseMs);
}

TEST_CASE(hvpp_signature_and_osccal_reads_and_index_handling) {
  Session s = preparedPp(true);
  const uint8_t sig[3] = {0x1E, 0x96, 0x02};
  for (uint8_t idx = 0; idx < 3; idx++) {
    hosthal::clearEvents();
    driveDataBus(sig[idx]);
    std::vector<uint8_t> out = testutil::send(s, (uint8_t)(0x110 + idx), {CMD_READ_SIGNATURE_PP, idx});
    CHECK(testutil::frameIsValid(out));
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{CMD_READ_SIGNATURE_PP, STATUS_CMD_OK, sig[idx]}));
    CHECK_EQ((int)s.signature[idx], (int)sig[idx]);
    int oeLow = findPinWrite(kLpOe, false);
    CHECK(oeLow >= 0);
    CHECK_EQ((int)levelAt(oeLow, kLpBs1), 0);  // signature read uses BS1=0
  }
  // Index > 2 is read and returned but not stored.
  hosthal::clearEvents();
  driveDataBus(0x77);
  std::vector<uint8_t> out = testutil::send(s, 0x70, {CMD_READ_SIGNATURE_PP, 3});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_SIGNATURE_PP, STATUS_CMD_OK, 0x77}));
  CHECK_EQ((int)s.signature[0], 0x1E);
  CHECK_EQ((int)s.signature[1], 0x96);
  CHECK_EQ((int)s.signature[2], 0x02);

  hosthal::clearEvents();
  driveDataBus(0x42);
  out = testutil::send(s, 0x71, {CMD_READ_OSCCAL_PP, 0x00});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_OSCCAL_PP, STATUS_CMD_OK, 0x42}));
  int oeLow = findPinWrite(kLpOe, false);
  CHECK(oeLow >= 0);
  CHECK_EQ((int)levelAt(oeLow, kLpBs1), 1);  // OSCCAL read uses BS1=1
}
