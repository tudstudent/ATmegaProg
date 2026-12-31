/*
  test_hvpp_control_stack.cpp
  Control-stack-driven HVPP engine tests: default ScratchMonkey stack fallback,
  uploaded stack override, all 8 operation groups x 4 byte-select pin mapping
  (bit1 ignored), stack-driven bus primitives, and stack-derived command
  traces (flash/EEPROM/fuse/lock/signature/OSCCAL/readByte).

  Control byte layout (AVR068 / ScratchMonkey HVPP, levels not inverted):
    bit0 BS2, bit1 unused, bit2 OE, bit3 WR, bit4 BS1, bit5 XA0, bit6 XA1,
    bit7 PAGEL.
  Index layout: 8 groups x 4 byte-select entries (low=0, high=1, ext=2, ext2=3):
    kLoadAddr=0, kLoadData=4, kLoadCommand=8, kDone=12, kCommitData=16,
    kEnableRead=20, kPageLoad=24, kInit=28.
*/

#include <vector>

#include "V2commands.h"
#include "config.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "targets/hvpp.h"
#include "test_runner.h"
#include "commands_test_utils.h"
#include "hvpp_test_utils.h"

using namespace hvpptest;
using cmdtest::expectSimpleResponse;
using cmdtest::fresh;

namespace {

// Standard avrdude/ScratchMonkey control stack for ATmega8/64/ATmega328.
const uint8_t kDefaultStack[32] = {
    0x0e, 0x1e, 0x0f, 0x1f,  // kLoadAddr    low, high, ext, ext2
    0x2e, 0x3e, 0x2f, 0x3f,  // kLoadData
    0x4e, 0x5e, 0x4f, 0x5f,  // kLoadCommand
    0x6e, 0x7e, 0x6f, 0x7f,  // kDone
    0x66, 0x76, 0x67, 0x77,  // kCommitData
    0x6a, 0x7a, 0x6b, 0x7b,  // kEnableRead
    0xbe, 0xfd, 0x00, 0x01,  // kPageLoad
    0x00, 0x00, 0x00, 0x00   // kInit (applied during entry before HV)
};

struct Levels {
  bool bs2, oe, wr, bs1, xa0, xa1, pagel;
};

Levels levelsOf(uint8_t b) {
  Levels l;
  l.bs2 = (b & 0x01) != 0;
  l.oe = (b & 0x04) != 0;
  l.wr = (b & 0x08) != 0;
  l.bs1 = (b & 0x10) != 0;
  l.xa0 = (b & 0x20) != 0;
  l.xa1 = (b & 0x40) != 0;
  l.pagel = (b & 0x80) != 0;
  return l;
}

// Pin levels after events[0..eventIndex-1]; -1 means after all events.
void expectLevels(int eventIndex, uint8_t pattern) {
  const Levels l = levelsOf(pattern);
  const int idx =
      eventIndex < 0 ? (int)hosthal::events().size() : eventIndex;
  CHECK_EQ((int)levelAt(idx, kLpBs2), (int)l.bs2);
  CHECK_EQ((int)levelAt(idx, kLpOe), (int)l.oe);
  CHECK_EQ((int)levelAt(idx, kLpWr), (int)l.wr);
  CHECK_EQ((int)levelAt(idx, kLpBs1), (int)l.bs1);
  CHECK_EQ((int)levelAt(idx, kLpXa0), (int)l.xa0);
  CHECK_EQ((int)levelAt(idx, kLpXa1), (int)l.xa1);
  CHECK_EQ((int)levelAt(idx, kLpPagel), (int)l.pagel);
}

// Index of the DelayUs(1) settle event that ends the apply containing
// eventIndex (applyHvppControls writes 7 pins then delays 1 us).
int applySettle(int eventIndex) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (int i = eventIndex; i < (int)ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayUs && ev[i].a == 1) return i;
  }
  return -1;
}

void expectApplyPattern(int eventIndex, uint8_t pattern) {
  int s = applySettle(eventIndex);
  CHECK(s >= 0);
  if (s >= 0) expectLevels(s, pattern);
}

bool ddrBit(uint8_t lp) {
  PinRef p = logicalPin(lp);
  return (hosthal::ddrReg(p.port) & p.mask) != 0;
}

void uploadStack(Session& s, uint8_t seq, const uint8_t stack[32]) {
  std::vector<uint8_t> body;
  body.reserve(33);
  body.push_back(CMD_SET_CONTROL_STACK);
  for (int i = 0; i < 32; i++) body.push_back(stack[i]);
  std::vector<uint8_t> out = testutil::send(s, seq, body);
  cmdtest::expectSimpleResponse(out, seq, CMD_SET_CONTROL_STACK,
                                STATUS_CMD_OK);
}

}  // namespace

TEST_CASE(hvpp_default_control_stack_and_fallback) {
  Session s = fresh();
  // Branch 4/5 defaults are kept: stored stack zero and Loaded == false.
  CHECK_EQ(s.controlStackLoaded, false);
  for (int i = 0; i < 32; i++) CHECK_EQ((int)s.controlStack[i], 0);
  // The engine falls back to the built-in ATmega8/64/328 ScratchMonkey stack.
  for (int i = 0; i < 32; i++) {
    CHECK_EQ((int)hvppControlStackByte(s, (uint8_t)i),
             (int)kDefaultStack[i]);
  }
  // Spot checks against the verified group table.
  CHECK_EQ((int)hvppControlStackByte(s, HVPP_OP_LOAD_ADDR + HVPP_BS_LOW), 0x0e);
  CHECK_EQ((int)hvppControlStackByte(s, HVPP_OP_LOAD_DATA + HVPP_BS_LOW), 0x2e);
  CHECK_EQ((int)hvppControlStackByte(s, HVPP_OP_LOAD_CMD + HVPP_BS_LOW), 0x4e);
  CHECK_EQ((int)hvppControlStackByte(s, HVPP_OP_DONE + HVPP_BS_LOW), 0x6e);
  CHECK_EQ((int)hvppControlStackByte(s, HVPP_OP_COMMIT_DATA + HVPP_BS_LOW), 0x66);
  CHECK_EQ((int)hvppControlStackByte(s, HVPP_OP_ENABLE_READ + HVPP_BS_LOW), 0x6a);
  CHECK_EQ((int)hvppControlStackByte(s, HVPP_OP_PAGE_LOAD + HVPP_BS_LOW), 0xbe);
  CHECK_EQ((int)hvppControlStackByte(s, HVPP_OP_PAGE_LOAD + HVPP_BS_HIGH), 0xfd);

  // Uploaded stack replaces the fallback as-is.
  uint8_t uploaded[32];
  for (int i = 0; i < 32; i++) uploaded[i] = (uint8_t)(0x80 + i * 3);
  uploadStack(s, 0x10, uploaded);
  CHECK_EQ(s.controlStackLoaded, true);
  for (int i = 0; i < 32; i++) {
    CHECK_EQ((int)s.controlStack[i], (int)uploaded[i]);
    CHECK_EQ((int)hvppControlStackByte(s, (uint8_t)i), (int)uploaded[i]);
  }

  // Uploaded all-zero stack is used as uploaded (drives zeros, see below).
  uint8_t zeros[32];
  for (int i = 0; i < 32; i++) zeros[i] = 0;
  uploadStack(s, 0x11, zeros);
  CHECK_EQ(s.controlStackLoaded, true);
  for (int i = 0; i < 32; i++) {
    CHECK_EQ((int)s.controlStack[i], 0);
    CHECK_EQ((int)hvppControlStackByte(s, (uint8_t)i), 0);
  }
}

TEST_CASE(hvpp_apply_controls_maps_every_op_and_byte_sel) {
  const uint8_t ops[8] = {
      HVPP_OP_LOAD_ADDR, HVPP_OP_LOAD_DATA, HVPP_OP_LOAD_CMD, HVPP_OP_DONE,
      HVPP_OP_COMMIT_DATA, HVPP_OP_ENABLE_READ, HVPP_OP_PAGE_LOAD,
      HVPP_OP_INIT};

  // Default fallback through the engine: ext2 read-enable is 0x7b
  // (OE=0, BS2=1, BS1=1).
  {
    Session d = preparedPp(true);
    CHECK_EQ(d.controlStackLoaded, false);
    hosthal::clearEvents();
    applyHvppControls(d, HVPP_OP_ENABLE_READ, HVPP_BS_EXT2);
    expectLevels(-1, 0x7b);
  }

  for (int oi = 0; oi < 8; oi++) {
    for (int bs = 0; bs < 4; bs++) {
      Session s = preparedPp(true);
      const uint8_t entry = (uint8_t)(ops[oi] + bs);
      // Bit1 is always set in the pattern and must be ignored.
      const uint8_t pattern = (uint8_t)(((int)entry * 29 + 0x11) | 0x02);
      s.controlStack[entry] = pattern;
      s.controlStackLoaded = true;
      hosthal::clearEvents();
      applyHvppControls(s, ops[oi], (uint8_t)bs);
      // Strobe-safe phased apply: every phase updates all control pins in one
      // atomic PORTC write on the bare fixture, or 7 ordered per-pin writes
      // on the shield fallback, then settles 1 us. The final phase leaves the
      // requested pattern applied.
      const std::vector<hosthal::Event>& ev = hosthal::events();
      int portWrites = 0;
      int ddrWrites = 0;
      int settle1 = 0;
      for (const hosthal::Event& e : ev) {
        if (e.type == hosthal::EventType::PortWrite) portWrites++;
        if (e.type == hosthal::EventType::DdrWrite) ddrWrites++;
        if (e.type == hosthal::EventType::DelayUs && e.a == 1) settle1++;
      }
      CHECK_EQ(ddrWrites, 0);
      CHECK(settle1 >= 1);
      CHECK(ev.back().type == hosthal::EventType::DelayUs);
      CHECK_EQ((int)ev.back().a, 1);
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
      // One atomic control-port write per phase, never individual pins.
      CHECK_EQ(portWrites, settle1);
      for (const hosthal::Event& e : ev) {
        if (e.type == hosthal::EventType::PortWrite) {
          CHECK_EQ((int)e.a, (int)HAL_PORTC);
        }
      }
#else
      // Fallback writes all 7 control pins per phase (non-strobe first).
      CHECK_EQ(portWrites, settle1 * 7);
#endif
      expectLevels(-1, pattern);

      // Clearing bit1 only leaves every mapped pin level unchanged.
      s.controlStack[entry] = (uint8_t)(pattern ^ 0x02);
      hosthal::clearEvents();
      applyHvppControls(s, ops[oi], (uint8_t)bs);
      CHECK(hosthal::events().back().type == hosthal::EventType::DelayUs);
      CHECK_EQ((int)hosthal::events().back().a, 1);
      expectLevels(-1, pattern);
    }
  }

  // No stale pin state: every apply explicitly writes all 7 pins per phase.
  Session s = preparedPp(true);
  s.controlStackLoaded = true;
  for (int i = 0; i < 32; i++) s.controlStack[i] = 0x00;
  s.controlStack[HVPP_OP_DONE + HVPP_BS_LOW] = 0xFF;  // all mapped pins high
  hosthal::clearEvents();
  applyHvppControls(s, HVPP_OP_DONE, HVPP_BS_LOW);
  expectLevels(-1, 0xFF);
  // 0x02 sets only the unused bit1: every mapped pin goes low.
  s.controlStack[HVPP_OP_DONE + HVPP_BS_LOW] = 0x02;
  hosthal::clearEvents();
  applyHvppControls(s, HVPP_OP_DONE, HVPP_BS_LOW);
  expectLevels(-1, 0x00);
  // 0x00 produces the same mapped levels as 0x02 (bit1 ignored).
  s.controlStack[HVPP_OP_DONE + HVPP_BS_LOW] = 0x00;
  hosthal::clearEvents();
  applyHvppControls(s, HVPP_OP_DONE, HVPP_BS_LOW);
  expectLevels(-1, 0x00);
}

TEST_CASE(hvpp_read_byte_stack_sequence) {
  Session s = preparedPp(true);
  CHECK_EQ(s.controlStackLoaded, false);
  hosthal::clearEvents();
  loadCommand(s, 0x08);  // leaves the data bus as output
  for (int i = 0; i < 8; i++) {
    CHECK(ddrBit((uint8_t)(kLpData0 + i)));
  }
  driveDataBus(0xA5);
  hosthal::clearEvents();

  const uint8_t val = readByte(s, HVPP_BS_EXT2);
  CHECK_EQ((int)val, 0xA5);
  // ReadByte restores the DATA bus to output/idle 0x00 after kDone
  // (ScratchMonkey parity), so the following load operation drives cleanly.
  for (int i = 0; i < 8; i++) {
    CHECK(ddrBit((uint8_t)(kLpData0 + i)));
  }
  CHECK_EQ((int)dataBusAt((int)hosthal::events().size()), 0);

  const std::vector<hosthal::Event>& ev = hosthal::events();
  std::vector<int> delays;
  for (size_t i = 0; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayUs && ev[i].a == 1) {
      delays.push_back((int)i);
    }
  }
  // Strobe-safe phases:
  //   kLoadData ext2 settle (0x3f),
  //   kEnableRead setup (0x7f, OE inactive) settle,
  //   kEnableRead assert (0x7b, OE low) settle,
  //   1 us OE access wait (0x7b),
  //   kDone release (0x7f, OE high holding BS) settle,
  //   kDone idle (0x6e) settle.
  CHECK_EQ((size_t)delays.size(), (size_t)6);
  if (delays.size() == 6) {
    const int u0 = delays[0], u1 = delays[1], u2 = delays[2];
    const int u3 = delays[3], u4 = delays[4], u5 = delays[5];
    expectLevels(u0, 0x3f);  // kLoadData ext2 (OE high)
    expectLevels(u1, 0x7f);  // enable-read setup: BS2=1,BS1=1,XA=11,OE high
    CHECK_EQ((int)levelAt(u2, kLpOe), 0);  // kEnableRead ext2: OE low
    expectLevels(u2, 0x7b);
    // The 1 us OE access wait follows the enable-read settle directly.
    CHECK_EQ(u3, u2 + 1);
    expectLevels(u3, 0x7b);
    // kDone releases OE first while holding BS2=1/BS1=1 (tOHDZ/hold), then
    // applies the kDone low idle pattern (BS2=0,BS1=0,XA=11,OE/WR high).
    expectLevels(u4, 0x7f);
    CHECK_EQ((int)levelAt(u4, kLpOe), 1);
    expectLevels(u5, 0x6e);
    // dataMode(INPUT) tri-stated the data bus before the first control phase.
    const PinRef p0 = logicalPin(kLpData0);
    bool inputBefore = false;
    for (int i = 0; i < u0; i++) {
      if (ev[i].type == hosthal::EventType::DdrWrite && ev[i].a == p0.port &&
          (ev[i].b & p0.mask) == 0) {
        inputBefore = true;
      }
    }
    CHECK(inputBefore);
  }
  // OE returns high and BS1/BS2/XA are restored idle after the read.
  expectLevels(-1, 0x6e);
}

TEST_CASE(hvpp_program_flash_stack_trace) {
  Session s = preparedPp(true);
  CHECK_EQ(s.controlStackLoaded, false);
  std::vector<uint8_t> out =
      testutil::send(s, 0xA0, {CMD_LOAD_ADDRESS, 0x00, 0x00, 0x01, 0xF0});
  expectSimpleResponse(out, 0xA0, CMD_LOAD_ADDRESS, STATUS_CMD_OK);
  hosthal::clearEvents();

  // 2 words at 0x01F0, page mode + commit, poll 5 ms.
  out = testutil::send(s, 0xA1, {CMD_PROGRAM_FLASH_PP, 0x00, 0x04, 0x81, 5,
                                 0x11, 0x22, 0x33, 0x44});
  expectSimpleResponse(out, 0xA1, CMD_PROGRAM_FLASH_PP, STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0x1F2);

  // PAGEL pulses come from pageLoad(high): kPageLoad high (0xfd) raises PAGEL
  // with BS2=1,BS1=1; the phase sequencer then lowers PAGEL while holding
  // those BS/XA levels (0x7d, >=1 us tPLBX hold) before applying kDone high
  // (0x7e), one pulse per word.
  int pidx = findPinEdge(kLpPagel, true);
  for (int word = 0; word < 2; word++) {
    CHECK(pidx >= 0);
    if (pidx < 0) break;
    expectApplyPattern(pidx, 0xfd);  // PAGEL=1, BS2=1, BS1=1, OE=1, WR=1
    int doneHigh = findPinEdge(kLpPagel, false, (size_t)pidx + 1);
    CHECK(doneHigh > pidx);
    if (doneHigh > pidx) {
      expectApplyPattern(doneHigh, 0x7d);  // PAGEL=0, hold BS2=1,BS1=1,XA0=1
      const int relSettle = applySettle(doneHigh);
      const int doneIdle = applySettle(relSettle + 1);
      CHECK(doneIdle > relSettle);
      if (doneIdle > relSettle) expectLevels(doneIdle, 0x7e);  // PAGEL=0, BS1=1
    }
    pidx = findPinEdge(kLpPagel, true, (size_t)doneHigh + 1);
  }
  CHECK_EQ(pidx, -1);  // exactly two PAGEL pulses

  // Commit: loadAddress(high, start>>8) then commitWrite(low) =
  // kDone low (0x6e) -> kCommitData low (0x66, WR=0) -> kDone low (0x6e).
  int wrLow = findPinWrite(kLpWr, false);
  CHECK(wrLow >= 0);
  expectApplyPattern(wrLow, 0x66);  // BS2=0,BS1=0,OE=1,PAGEL=0,XA idle,WR=0
  int wrHigh = findPinWrite(kLpWr, true, (size_t)wrLow + 1);
  CHECK(wrHigh > wrLow);
  expectApplyPattern(wrHigh, 0x6e);  // WR=1, BS1=BS2=0, XA idle, OE=1
  const std::vector<hosthal::Event>& ev = hosthal::events();
  int pulseUs1 = 0;
  for (size_t i = (size_t)wrLow + 1; i < (size_t)wrHigh && i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayUs && ev[i].a == 1) pulseUs1++;
  }
  CHECK_EQ(pulseUs1, 2);  // apply settle + 1 us commit pulse

  // XTAL ops before commit: command 0x10, word0 addr/data lo/hi, word1
  // addr/data lo/hi, then high-address load using START address >> 8 = 0x01.
  std::vector<int> ops = xtalRises(0, (size_t)wrLow);
  CHECK_EQ((size_t)ops.size(), (size_t)8);
  if (ops.size() == 8) {
    expectLevels(ops[0], 0x4e);  // kLoadCommand low
    CHECK(isCommand(decodeXtalOp(ops[0]), 0x10));
    expectLevels(ops[1], 0x0e);  // kLoadAddr low
    CHECK(isAddress(decodeXtalOp(ops[1]), 0xF0, false));
    expectLevels(ops[2], 0x2e);  // kLoadData low
    CHECK(isData(decodeXtalOp(ops[2]), 0x11, false));
    expectLevels(ops[3], 0x3e);  // kLoadData high
    CHECK(isData(decodeXtalOp(ops[3]), 0x22, true));
    expectLevels(ops[4], 0x0e);
    CHECK(isAddress(decodeXtalOp(ops[4]), 0xF1, false));
    expectLevels(ops[5], 0x2e);
    CHECK(isData(decodeXtalOp(ops[5]), 0x33, false));
    expectLevels(ops[6], 0x3e);
    CHECK(isData(decodeXtalOp(ops[6]), 0x44, true));
    expectLevels(ops[7], 0x1e);  // kLoadAddr high: BS1=1, BS2=0
    CHECK(isAddress(decodeXtalOp(ops[7]), 0x01, true));
  }

  // loadCommand(0x00) at the end leaves flash programming mode.
  std::vector<int> allOps = xtalRises();
  CHECK_EQ(allOps.size(), ops.size() + 1);
  if (!allOps.empty()) {
    CHECK(allOps.back() > wrHigh);
    expectLevels(allOps.back(), 0x4e);
    CHECK(isCommand(decodeXtalOp(allOps.back()), 0x00));
  }
  expectLevels(-1, 0x4e);
}

TEST_CASE(hvpp_program_eeprom_stack_patterns) {
  Session s = preparedPp(true);
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0xB0, {CMD_PROGRAM_EEPROM_PP, 0x00, 0x02, 0x81, 5,
                               0x5A, 0xA5});
  expectSimpleResponse(out, 0xB0, CMD_PROGRAM_EEPROM_PP, STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)2);

  // pageLoad(low): kPageLoad low (0xbe, PAGEL=1) then PAGEL low holding the
  // kPageLoad BS1=1/XA0=1 levels (0x3e, >=1 us tPLBX hold) before kDone low
  // (0x6e) changes BS/XA.
  int pidx = findPinEdge(kLpPagel, true);
  for (int byte = 0; byte < 2; byte++) {
    CHECK(pidx >= 0);
    if (pidx < 0) break;
    expectApplyPattern(pidx, 0xbe);
    int doneLow = findPinEdge(kLpPagel, false, (size_t)pidx + 1);
    CHECK(doneLow > pidx);
    if (doneLow > pidx) {
      expectApplyPattern(doneLow, 0x3e);  // PAGEL=0, hold BS1=1, XA0=1
      const int relSettle = applySettle(doneLow);
      const int doneIdle = applySettle(relSettle + 1);
      CHECK(doneIdle > relSettle);
      if (doneIdle > relSettle) expectLevels(doneIdle, 0x6e);
    }
    pidx = findPinEdge(kLpPagel, true, (size_t)doneLow + 1);
  }
  CHECK_EQ(pidx, -1);

  // commitWrite(low): WR low with BS1=BS2=0, then loadCommand(0x00).
  int wrLow = findPinWrite(kLpWr, false);
  CHECK(wrLow >= 0);
  expectApplyPattern(wrLow, 0x66);
  expectLevels(-1, 0x4e);
  std::vector<int> allOps = xtalRises();
  CHECK(!allOps.empty());
  if (!allOps.empty()) CHECK(isCommand(decodeXtalOp(allOps.back()), 0x00));
}

TEST_CASE(hvpp_fuse_lock_stack_patterns_and_restore) {
  // Write fuse commit patterns and datasheet BS1/BS2 values:
  // low 0x66 (BS 00), high 0x76 (BS 01), ext 0x67 (BS 10).
  const uint8_t writePattern[3] = {0x66, 0x76, 0x67};
  const uint8_t wrBs2[3] = {0, 0, 1};
  const uint8_t wrBs1[3] = {0, 1, 0};
  for (uint8_t fuse = 0; fuse < 3; fuse++) {
    Session s = preparedPp(true);
    hosthal::clearEvents();
    std::vector<uint8_t> out =
        testutil::send(s, (uint8_t)(0xE0 + fuse),
                       {CMD_PROGRAM_FUSE_PP, fuse, 0x5A, 0, 5});
    expectSimpleResponse(out, (uint8_t)(0xE0 + fuse), CMD_PROGRAM_FUSE_PP,
                         STATUS_CMD_OK);
    int wrLow = findPinWrite(kLpWr, false);
    CHECK(wrLow >= 0);
    int wrSettle = applySettle(wrLow);
    CHECK(wrSettle >= 0);
    expectLevels(wrSettle, writePattern[fuse]);
    CHECK_EQ((int)levelAt(wrSettle, kLpBs2), (int)wrBs2[fuse]);
    CHECK_EQ((int)levelAt(wrSettle, kLpBs1), (int)wrBs1[fuse]);
    int wrHigh = findPinWrite(kLpWr, true, (size_t)wrLow + 1);
    CHECK(wrHigh > wrLow);
    // Datasheet: restore BS1=0/BS2=0 after fuse write; final state is the
    // stack kDone low pattern (0x6e).
    expectLevels(-1, 0x6e);
  }

  // Read fuse patterns: low byteSel0 0x6a (BS 00), high byteSel3 0x7b
  // (BS 11), ext byteSel2 0x6b (BS 10).
  const uint8_t readPattern[3] = {0x6a, 0x7b, 0x6b};
  for (uint8_t fuse = 0; fuse < 3; fuse++) {
    Session s = preparedPp(true);
    const uint8_t value = (uint8_t)(0x30 + fuse);
    driveDataBus(value);
    hosthal::clearEvents();
    std::vector<uint8_t> out =
        testutil::send(s, (uint8_t)(0xF0 + fuse), {CMD_READ_FUSE_PP, fuse});
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{CMD_READ_FUSE_PP, STATUS_CMD_OK,
                                         value}));
    int oeLow = findPinWrite(kLpOe, false);
    CHECK(oeLow >= 0);
    expectApplyPattern(oeLow, readPattern[fuse]);
    // kDone low after the read restores OE high and BS1=BS2=0.
    expectLevels(-1, 0x6e);
  }

  // Lock read: byteSel high 0x7a (BS2=0, BS1=1, OE=0).
  {
    Session s = preparedPp(true);
    driveDataBus(0x3F);
    hosthal::clearEvents();
    std::vector<uint8_t> out =
        testutil::send(s, 0xF4, {CMD_READ_LOCK_PP, 0});
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{CMD_READ_LOCK_PP, STATUS_CMD_OK,
                                         0x3F}));
    int oeLow = findPinWrite(kLpOe, false);
    CHECK(oeLow >= 0);
    expectApplyPattern(oeLow, 0x7a);
    expectLevels(-1, 0x6e);
  }

  // Lock program: commit low 0x66, final kDone low 0x6e.
  {
    Session s = preparedPp(true);
    hosthal::clearEvents();
    std::vector<uint8_t> out =
        testutil::send(s, 0xF5, {CMD_PROGRAM_LOCK_PP, 0, 0xFC, 0, 5});
    expectSimpleResponse(out, 0xF5, CMD_PROGRAM_LOCK_PP, STATUS_CMD_OK);
    int wrLow = findPinWrite(kLpWr, false);
    CHECK(wrLow >= 0);
    expectApplyPattern(wrLow, 0x66);
    expectLevels(-1, 0x6e);
  }

  // Signature read byteSel low 0x6a; OSCCAL read byteSel high 0x7a.
  {
    Session s = preparedPp(true);
    driveDataBus(0x1E);
    hosthal::clearEvents();
    std::vector<uint8_t> out =
        testutil::send(s, 0xF6, {CMD_READ_SIGNATURE_PP, 0});
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{CMD_READ_SIGNATURE_PP, STATUS_CMD_OK,
                                         0x1E}));
    int oeLow = findPinWrite(kLpOe, false);
    CHECK(oeLow >= 0);
    expectApplyPattern(oeLow, 0x6a);
    expectLevels(-1, 0x6e);
  }
  {
    Session s = preparedPp(true);
    driveDataBus(0x42);
    hosthal::clearEvents();
    std::vector<uint8_t> out =
        testutil::send(s, 0xF7, {CMD_READ_OSCCAL_PP, 0});
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{CMD_READ_OSCCAL_PP, STATUS_CMD_OK,
                                         0x42}));
    int oeLow = findPinWrite(kLpOe, false);
    CHECK(oeLow >= 0);
    expectApplyPattern(oeLow, 0x7a);
    expectLevels(-1, 0x6e);
  }
}

TEST_CASE(hvpp_uploaded_stack_overrides_default_and_zero_stack) {
  // Custom uploaded stack: kCommitData low changed to 0x76 (BS1=1 at WR low).
  Session s = preparedPp(true);
  uint8_t custom[32];
  for (int i = 0; i < 32; i++) custom[i] = kDefaultStack[i];
  custom[HVPP_OP_COMMIT_DATA + HVPP_BS_LOW] = 0x76;
  uploadStack(s, 0x60, custom);
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0x61, {CMD_PROGRAM_FLASH_PP, 0x00, 0x02, 0x81, 5,
                               0xAA, 0x55});
  expectSimpleResponse(out, 0x61, CMD_PROGRAM_FLASH_PP, STATUS_CMD_OK);
  int wrLow = findPinWrite(kLpWr, false);
  CHECK(wrLow >= 0);
  // The fake target sees the uploaded pattern (BS1 high during commit).
  int wrSettle = applySettle(wrLow);
  CHECK(wrSettle >= 0);
  expectLevels(wrSettle, 0x76);

  // Uploaded stack with WR bit removed from kCommitData low: no WR pulse.
  Session s2 = preparedPp(true);
  uint8_t noWr[32];
  for (int i = 0; i < 32; i++) noWr[i] = kDefaultStack[i];
  noWr[HVPP_OP_COMMIT_DATA + HVPP_BS_LOW] = 0x6e;  // WR stays high
  uploadStack(s2, 0x62, noWr);
  hosthal::clearEvents();
  out = testutil::send(s2, 0x63, {CMD_PROGRAM_FLASH_PP, 0x00, 0x02, 0x81, 5,
                                  0xAA, 0x55});
  expectSimpleResponse(out, 0x63, CMD_PROGRAM_FLASH_PP, STATUS_CMD_OK);
  CHECK_EQ(findPinWrite(kLpWr, false), -1);

  // Uploaded stack changing kEnableRead low alters read pin levels.
  Session s3 = preparedPp(true);
  uint8_t customRead[32];
  for (int i = 0; i < 32; i++) customRead[i] = kDefaultStack[i];
  customRead[HVPP_OP_ENABLE_READ + HVPP_BS_LOW] = 0x2a;  // OE=0, XA1=0
  driveDataBus(0x77);
  uploadStack(s3, 0x64, customRead);
  hosthal::clearEvents();
  out = testutil::send(s3, 0x65, {CMD_READ_FUSE_PP, 0});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_FUSE_PP, STATUS_CMD_OK,
                                       0x77}));
  int oeLow = findPinWrite(kLpOe, false);
  CHECK(oeLow >= 0);
  expectApplyPattern(oeLow, 0x2a);

  // All-zero uploaded stack drives all controls low (documented behavior).
  Session s4 = preparedPp(true);
  uint8_t zeros[32];
  for (int i = 0; i < 32; i++) zeros[i] = 0;
  uploadStack(s4, 0x66, zeros);
  hosthal::clearEvents();
  out = testutil::send(s4, 0x67, {CMD_CHIP_ERASE_PP, 0, 0});
  expectSimpleResponse(out, 0x67, CMD_CHIP_ERASE_PP, STATUS_CMD_OK);
  CHECK(findPinWrite(kLpWr, false) >= 0);
  expectLevels(-1, 0x00);
}

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
TEST_CASE(hvpp_bare_generic_fixture_any_hvpp_part_and_uploaded_stack) {
  // Bare HVPP is target-independent: a host-selected package (here profile 2,
  // ATtiny2313/AT90S1200 DIP20) must not switch the pin routing away from the
  // fixed D22-D40 signal fixture (profile 10 becomes the active session
  // package, deterministically for virtual card reporting), and the host must
  // be able to supply the target-specific control stack (avrdude
  // pp_controlstack) via CMD_SET_CONTROL_STACK. This mirrors programming an
  // ATtiny2313/ATmega328P through the passive adapter without any ATmega64A
  // assumption.
  const uint8_t packages[3] = {0, 1, 2};  // none, ATmega328P DIP28, ATtiny2313 DIP20
  for (int pi = 0; pi < 3; pi++) {
    Session s = cmdtest::fresh();
    s.currentMCUpackage = packages[pi];
    frontendInit();
    hosthal::clearEvents();
    driveRdy(true);

    // Target-specific control stack: commit-data low with BS1 high (0x76).
    uint8_t custom[32];
    for (int i = 0; i < 32; i++) custom[i] = kDefaultStack[i];
    custom[HVPP_OP_COMMIT_DATA + HVPP_BS_LOW] = 0x76;
    uploadStack(s, (uint8_t)(0x70 + pi), custom);

    std::vector<uint8_t> out =
        testutil::send(s, 0x78, {CMD_ENTER_PROGMODE_PP, 10, 0, 6, 0, 0, 0, 0});
    expectSimpleResponse(out, 0x78, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
    CHECK_EQ((int)s.currentMCUpackage, (int)ATMEGAPROG_BARE_HVPP_PROFILE);
    CHECK_EQ((int)s.currentMCU.size, 40);   // generic fixture loaded
    CHECK_EQ((int)s.HVPP.PAGEL, 9);         // fixed fixture mapping, not pkg 1/2
    CHECK_EQ((int)s.HVPP.XA1, 10);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_HVPP);

    hosthal::clearEvents();
    out = testutil::send(s, 0x79, {CMD_PROGRAM_FLASH_PP, 0x00, 0x02, 0x81, 5,
                                   0xAA, 0x55});
    expectSimpleResponse(out, 0x79, CMD_PROGRAM_FLASH_PP, STATUS_CMD_OK);
    int wrLow = findPinWrite(kLpWr, false);
    CHECK(wrLow >= 0);
    int wrSettle = applySettle(wrLow);
    CHECK(wrSettle >= 0);
    expectLevels(wrSettle, 0x76);  // uploaded per-part stack used

    out = testutil::send(s, 0x7A, {CMD_LEAVE_PROGMODE_PP, 0, 0});
    expectSimpleResponse(out, 0x7A, CMD_LEAVE_PROGMODE_PP, STATUS_CMD_OK);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  }
}
#endif
