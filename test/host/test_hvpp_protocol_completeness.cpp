/*
  test_hvpp_protocol_completeness.cpp
  Host tests for HVPP protocol completeness tasks HVPP-01..HVPP-11:
    - entry failure status/session cleanup, resetDelay ordering before HV,
      exact host latchCycles, kInit/kDone stack idle, strobe-safe atomic
      controls and DS8160 Table 32-7 timing, generic alternate entry/VCC
      capability, >64 KiB extended address byte, fuse ext2 selectors,
      readByte data-bus cleanup, entry pin-state/RDY hardening and STK600
      serial-dialect PP parity.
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

struct Levels {
  bool bs2, oe, wr, bs1, xa0, xa1, pagel;
};

Levels levelsOf(uint8_t b) {
  Levels l;
  // Control byte: bit0 BS2, bit2 OE, bit3 WR, bit4 BS1, bit5 XA0,
  // bit6 XA1, bit7 PAGEL; bit1 unused.
  l.bs2 = (b & 0x01) != 0;
  l.oe = (b & 0x04) != 0;
  l.wr = (b & 0x08) != 0;
  l.bs1 = (b & 0x10) != 0;
  l.xa0 = (b & 0x20) != 0;
  l.xa1 = (b & 0x40) != 0;
  l.pagel = (b & 0x80) != 0;
  return l;
}

void expectLevelsAt(int eventIndex, uint8_t pattern) {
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

void expectLevelsNow(uint8_t pattern) {
  expectLevelsAt((int)hosthal::events().size(), pattern);
}

int findDelayMsAt(uint32_t ms, size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayMs && ev[i].a == ms) {
      return (int)i;
    }
  }
  return -1;
}

int findDelayUsAt(uint32_t us, size_t from = 0, size_t to = (size_t)-1) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  if (to > ev.size()) to = ev.size();
  for (size_t i = from; i < to; i++) {
    if (ev[i].type == hosthal::EventType::DelayUs && ev[i].a == us) {
      return (int)i;
    }
  }
  return -1;
}

int countDelayMsRange(uint32_t ms, size_t from = 0, size_t to = (size_t)-1) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  if (to > ev.size()) to = ev.size();
  int n = 0;
  for (size_t i = from; i < to; i++) {
    if (ev[i].type == hosthal::EventType::DelayMs && ev[i].a == ms) n++;
  }
  return n;
}

int countDelayUsRange(uint32_t us, size_t from = 0, size_t to = (size_t)-1) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  if (to > ev.size()) to = ev.size();
  int n = 0;
  for (size_t i = from; i < to; i++) {
    if (ev[i].type == hosthal::EventType::DelayUs && ev[i].a == us) n++;
  }
  return n;
}

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
int findDigitalWriteAt(uint8_t pin, uint8_t level, size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DigitalWrite && ev[i].a == pin &&
        ev[i].b == level) {
      return (int)i;
    }
  }
  return -1;
}
#endif

uint64_t eventTime(int index) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  if (index < 0 || index >= (int)ev.size()) return 0;
  return ev[index].time_us;
}

bool ddrBitAt(int eventIndex, uint8_t lp) {
  PinRef pin = logicalPin(lp);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  bool out = false;
  const int limit = eventIndex < (int)ev.size() ? eventIndex : (int)ev.size();
  for (int i = 0; i < limit; i++) {
    if (ev[i].type == hosthal::EventType::DdrWrite && ev[i].a == pin.port) {
      out = (ev[i].b & pin.mask) != 0;
    }
  }
  return out;
}

bool portBitAt(int eventIndex, uint8_t lp) {
  return levelAt(eventIndex, lp);
}

std::vector<uint8_t> sendPp(Session& s, unsigned seq,
                            const std::vector<uint8_t>& body) {
  return testutil::send(s, (uint8_t)seq, body);
}

void expectResp(const std::vector<uint8_t>& resp, unsigned seq, uint8_t cmd,
                uint8_t status) {
  expectSimpleResponse(resp, (uint8_t)seq, cmd, status);
}

void uploadStack(Session& s, uint8_t seq, const uint8_t stack[32]) {
  std::vector<uint8_t> body;
  body.reserve(33);
  body.push_back(CMD_SET_CONTROL_STACK);
  for (int i = 0; i < 32; i++) body.push_back(stack[i]);
  std::vector<uint8_t> out = sendPp(s, seq, body);
  expectResp(out, seq, CMD_SET_CONTROL_STACK, STATUS_CMD_OK);
}

int findHvOnIndex() {
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  return findDigitalWriteAt(HVxP_ON_12V, HAL_LOW);
#else
  return cmdtest::findPortWrite(HAL_PORTG, 0x06, 0x04);  // D39=1, D40=0
#endif
}

}  // namespace

// ---------------------------------------------------------------------------
// HVPP-01: ENTER_PP failure status and session cleanup
// ---------------------------------------------------------------------------
TEST_CASE(hvpp01_enter_rdy_timeout_failed_status_cleanup_and_success) {
  Session s = fresh();
  s.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::clearEvents();
  driveRdy(false);

  std::vector<uint8_t> out = sendPp(
      s, 0x30, {CMD_ENTER_PROGMODE_PP, 0, 0, 6, 0, 0, 0, 0});
  // Only STATUS_CMD_OK / STATUS_CMD_FAILED are valid for ENTER_PROGMODE_PP
  // (AVR068 5.3.1 / AVR079 5.1).
  expectResp(out, 0x30, CMD_ENTER_PROGMODE_PP, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_ENTER_PROGMODE_PP);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);

  const std::vector<hosthal::Event>& ev = hosthal::events();
  const int hvOn = findHvOnIndex();
  CHECK(hvOn >= 0);
  // The 10 us HV-apply delay then exactly 5000 x 10 us (50 ms) RDY timeout.
  const int first10 = findDelayUsAt(10, (size_t)hvOn + 1);
  CHECK(first10 > hvOn);
  CHECK_EQ(countDelayUsRange(10, (size_t)first10 + 1, ev.size()), 5000);

  // Failed entry leaves target safe: HV off, RESET held low, bus/control
  // pins released.
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  CHECK_EQ((int)hosthal::pinOut(HVxP_ON_12V), (int)HAL_HIGH);  // 12 V off
  // Shield cleanup explicitly drives the selected ZIF RESET pin low after
  // releasing the package pins (logical pin s.currentMCU.RESET).
  {
    const PinRef rp = logicalPin(s.currentMCU.RESET);
    CHECK_EQ((int)(hosthal::ddrReg(rp.port) & rp.mask), (int)rp.mask);
    CHECK_EQ((int)(hosthal::portReg(rp.port) & rp.mask), 0);
    for (uint8_t p : {HAL_PORTF, HAL_PORTK, HAL_PORTL, HAL_PORTC, HAL_PORTA, HAL_PORTB}) {
      const uint8_t expectedDdr = (p == rp.port) ? rp.mask : 0;
      CHECK_EQ((int)hosthal::ddrReg(p), (int)expectedDdr);
    }
  }
#else
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), 0x02);  // D39=0, D40=1 reset low
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTG), 0x06);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTA), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTC), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTC), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTD), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTD), 0);
#endif
  // Later PP command rejected as not in HVPP session (no pin activity).
  expectFailedNoActivity(s, 0x31, {CMD_READ_SIGNATURE_PP, 0},
                         CMD_READ_SIGNATURE_PP);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);

  // Success path unchanged (RDY ready -> OK, session active, fields stored).
  Session ok = fresh();
  ok.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::clearEvents();
  driveRdy(true);
  out = sendPp(
      ok, 0x32, {CMD_ENTER_PROGMODE_PP, 2, 3, 6, 0, 0, 0, 0});
  expectResp(out, 0x32, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ((int)ok.progMode, (int)STK_PROGMODE_HVPP);
  CHECK_EQ((int)ok.STKError, 0);
  CHECK_EQ((int)ok.STKP_stabDelay, 2);
  CHECK_EQ((int)ok.STKP_progModeDelay, 3);
  CHECK_EQ((int)ok.STKP_latchCycles, 6);
  out = sendPp(ok, 0x33, {CMD_LEAVE_PROGMODE_PP, 0, 0});
  expectResp(out, 0x33, CMD_LEAVE_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ((int)ok.progMode, (int)STK_PROGMODE_NONE);
}

// ---------------------------------------------------------------------------
// HVPP-02: resetDelayMs + resetDelayUs*10 before RESET goes high (+12 V)
// ---------------------------------------------------------------------------
TEST_CASE(hvpp02_reset_delay_before_reset_high_and_hv_on) {
  Session s = fresh();
  s.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::clearEvents();
  driveRdy(true);

  // stab=0, prog=0, latch=6, toggleVtg=1, powerOff=0, resetMs=2, resetUs=7.
  std::vector<uint8_t> out = sendPp(
      s, 0x40, {CMD_ENTER_PROGMODE_PP, 0, 0, 6, 1, 0, 2, 7});
  expectResp(out, 0x40, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);

  const std::vector<hosthal::Event>& ev = hosthal::events();
  const int rstMs = findDelayMsAt(2);
  const int rstUs = findDelayUsAt(70);  // resetDelayUs is x10 us
  const int hvOn = findHvOnIndex();
  const std::vector<int> rises = xtalRises();
  CHECK(rstMs >= 0);
  CHECK(rstUs > rstMs);
  CHECK(hvOn > rstUs);
  CHECK(!rises.empty());
  if (!rises.empty()) CHECK(rises.back() < rstMs);
  // Both delays elapse before RESET-high/HV-on (difference of timestamps).
  CHECK(ev[hvOn].time_us - ev[rstMs].time_us >= 2070);
  CHECK_EQ(countDelayMsRange(2, (size_t)hvOn + 1), 0);
  CHECK_EQ(countDelayUsRange(70, (size_t)hvOn + 1), 0);

  // Zero reset delays leave the existing ordering (no ms delay, no 70 us).
  Session s2 = fresh();
  s2.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::clearEvents();
  driveRdy(true);
  out = sendPp(s2, 0x41, {CMD_ENTER_PROGMODE_PP, 0, 0, 6, 0, 0, 0, 0});
  expectResp(out, 0x41, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ(countDelayMsRange(2), 0);
  CHECK_EQ(findDelayUsAt(70), -1);
  const int hvOn2 = findHvOnIndex();
  const std::vector<int> rises2 = xtalRises();
  CHECK(hvOn2 > 0);
  if (!rises2.empty()) CHECK(rises2.back() < hvOn2);
}

// ---------------------------------------------------------------------------
// HVPP-03: honor host latchCycles exactly
// ---------------------------------------------------------------------------
TEST_CASE(hvpp03_latch_cycles_honored_exactly) {
  const uint8_t values[] = {0, 1, 5, 6, 255};
  for (uint8_t v : values) {
    Session s = fresh();
    s.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
    frontendInit();
    hosthal::clearEvents();
    driveRdy(true);
    std::vector<uint8_t> out = sendPp(
        s, (uint8_t)(0x50 + v), {CMD_ENTER_PROGMODE_PP, 0, 0, v, 0, 0, 0, 0});
    expectResp(out, (uint8_t)(0x50 + v), CMD_ENTER_PROGMODE_PP,
                         STATUS_CMD_OK);
    CHECK_EQ((int)s.STKP_latchCycles, (int)v);
    CHECK_EQ((int)xtalRises().size(), (int)v);
    CHECK_EQ(countPinEdges(kLpXtal, true), (int)v);
    CHECK_EQ(countPinEdges(kLpXtal, false), (int)v);
  }
}

// ---------------------------------------------------------------------------
// HVPP-04: apply control-stack kInit during entry and kDone post-entry
// ---------------------------------------------------------------------------
TEST_CASE(hvpp04_kinit_applied_at_entry_and_kdone_idle_after) {
  // Default stack: kInit low = 0x00 before HV; kDone low = 0x6e idle after.
  Session s = fresh();
  s.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::clearEvents();
  driveRdy(true);
  std::vector<uint8_t> out = sendPp(
      s, 0x60, {CMD_ENTER_PROGMODE_PP, 0, 0, 6, 0, 0, 0, 0});
  expectResp(out, 0x60, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  const int hvOn = findHvOnIndex();
  CHECK(hvOn >= 0);
  expectLevelsAt(hvOn, 0x00);                 // kInit applied before HV
  expectLevelsNow(0x6e);                      // kDone low idle after entry
  for (int i = 0; i < 8; i++) {
    CHECK(ddrBitAt((int)hosthal::events().size(),
                   (uint8_t)(kLpData0 + i)));   // data bus restored output
  }

  // Uploaded custom stack with distinctive kInit (0x55) and kDone (0x6f)
  // bytes: whole control bytes are applied at the expected entry points.
  Session c = fresh();
  c.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::clearEvents();
  driveRdy(true);
  uint8_t stack[32];
  for (int i = 0; i < 32; i++) stack[i] = 0;
  // Build from the built-in default stack via a temporary session because
  // hvppControlStackByte requires a Session.
  {
    uint8_t def[32] = {
        0x0e, 0x1e, 0x0f, 0x1f, 0x2e, 0x3e, 0x2f, 0x3f,
        0x4e, 0x5e, 0x4f, 0x5f, 0x6e, 0x7e, 0x6f, 0x7f,
        0x66, 0x76, 0x67, 0x77, 0x6a, 0x7a, 0x6b, 0x7b,
        0xbe, 0xfd, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00};
    for (int i = 0; i < 32; i++) stack[i] = def[i];
  }
  stack[HVPP_OP_INIT + HVPP_BS_LOW] = 0x55;
  stack[HVPP_OP_DONE + HVPP_BS_LOW] = 0x6f;
  uploadStack(c, 0x61, stack);
  hosthal::clearEvents();
  out = sendPp(c, 0x62, {CMD_ENTER_PROGMODE_PP, 0, 0, 6, 0, 0, 0, 0});
  expectResp(out, 0x62, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  const int hvOn2 = findHvOnIndex();
  CHECK(hvOn2 >= 0);
  expectLevelsAt(hvOn2, 0x55);  // custom kInit held through HV application
  expectLevelsNow(0x6f);        // custom kDone idle after entry
  out = sendPp(c, 0x63, {CMD_LEAVE_PROGMODE_PP, 0, 0});
  expectResp(out, 0x63, CMD_LEAVE_PROGMODE_PP, STATUS_CMD_OK);
}

// ---------------------------------------------------------------------------
// HVPP-05: atomic control write hook and strobe-safe phased fallback
// ---------------------------------------------------------------------------
TEST_CASE(hvpp05_atomic_control_write_and_strobe_safe_sequence) {
  // Simple non-strobe transition: one control phase.
  Session s = preparedPp(true);
  hosthal::clearEvents();
  applyHvppControls(s, HVPP_OP_LOAD_DATA, HVPP_BS_LOW);  // default 0x2e
  expectLevelsNow(0x2e);
  {
    const std::vector<hosthal::Event>& ev = hosthal::events();
    int portWrites = 0;
    int ddrWrites = 0;
    int delays1 = 0;
    for (const hosthal::Event& e : ev) {
      if (e.type == hosthal::EventType::PortWrite) portWrites++;
      if (e.type == hosthal::EventType::DdrWrite) ddrWrites++;
      if (e.type == hosthal::EventType::DelayUs && e.a == 1) delays1++;
    }
    CHECK_EQ(ddrWrites, 0);
    CHECK_EQ(delays1, 1);
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
    // Bare fixed fixture: all 7 controls on PORTC, one atomic port write.
    CHECK_EQ(portWrites, 1);
    CHECK_EQ((size_t)ev.size(), (size_t)2);
    if (!ev.empty() && ev[0].type == hosthal::EventType::PortWrite) {
      CHECK_EQ((int)ev[0].a, (int)HAL_PORTC);
      // 0x2e -> BS2=0,PAGEL=0,XA1=0,XA0=1,BS1=0,WR=1,OE=1 = 0x68.
      CHECK_EQ((int)ev[0].b, 0x68);
    }
#else
    // Shield fallback: ordered 7 per-pin writes then 1 us settle.
    CHECK_EQ(portWrites, 7);
    CHECK_EQ((size_t)ev.size(), (size_t)8);
#endif
  }

  // Custom stack where commit BS bits differ from kDone (commit low 0x76
  // BS1=1/BS2=0 vs kDone low 0x6e BS1=0/BS2=0): strobe-safe phasing updates
  // BS/XA with strobes inactive and settles >=1 us before asserting WR low,
  // holding the committed BS bits through WR high before restoring kDone.
  Session c = preparedPp(true);
  uint8_t stack[32];
  const uint8_t def[32] = {
      0x0e, 0x1e, 0x0f, 0x1f, 0x2e, 0x3e, 0x2f, 0x3f,
      0x4e, 0x5e, 0x4f, 0x5f, 0x6e, 0x7e, 0x6f, 0x7f,
      0x66, 0x76, 0x67, 0x77, 0x6a, 0x7a, 0x6b, 0x7b,
      0xbe, 0xfd, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00};
  for (int i = 0; i < 32; i++) stack[i] = def[i];
  stack[HVPP_OP_COMMIT_DATA + HVPP_BS_LOW] = 0x76;
  uploadStack(c, 0x70, stack);
  hosthal::clearEvents();
  applyHvppControls(c, HVPP_OP_COMMIT_DATA, HVPP_BS_LOW);
  expectLevelsNow(0x76);
  {
    const std::vector<hosthal::Event>& ev = hosthal::events();
    // Two phases: setup (BS1=1, WR high 0x7e) + assert (WR low 0x76).
    const int bs1Rise = findPinEdge(kLpBs1, true, 0, ev.size(), false);
    const int wrFall = findPinEdge(kLpWr, false, 0, ev.size(), true);
    CHECK(bs1Rise >= 0);
    CHECK(wrFall > bs1Rise);
    CHECK_EQ((int)levelAt(wrFall, kLpBs1), 1);
    // BS1 valid >=1 us before WR low (phase setup delay).
    CHECK(eventTime(wrFall) - eventTime(bs1Rise) >= 1);
    CHECK(findDelayUsAt(1, (size_t)bs1Rise, (size_t)wrFall) >= 0);
    int portWrites = 0;
    int delays1 = 0;
    for (const hosthal::Event& e : ev) {
      if (e.type == hosthal::EventType::PortWrite) portWrites++;
      if (e.type == hosthal::EventType::DelayUs && e.a == 1) delays1++;
    }
    CHECK_EQ(delays1, 2);
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
    CHECK_EQ(portWrites, 2);   // one atomic write per phase
#else
    CHECK_EQ(portWrites, 14);  // 7 ordered per-pin writes per phase
#endif
  }
  // Release back to kDone low holds BS1 until after WR high + hold delay.
  hosthal::clearEvents();
  applyHvppControls(c, HVPP_OP_DONE, HVPP_BS_LOW);
  expectLevelsNow(0x6e);
  {
    const std::vector<hosthal::Event>& ev = hosthal::events();
    const int wrRise = findPinEdge(kLpWr, true, 0, ev.size(), false);
    CHECK(wrRise >= 0);
    const int relSettle = findDelayUsAt(1, (size_t)wrRise, ev.size());
    CHECK(relSettle > wrRise);
    // Release phase keeps the committed BS1=1 and WR high (0x7e).
    if (relSettle > wrRise) expectLevelsAt(relSettle, 0x7e);
    const int bs1Fall = findPinEdge(kLpBs1, false, (size_t)relSettle + 1,
                                    ev.size(), true);
    CHECK(bs1Fall > relSettle);
    CHECK(eventTime(bs1Fall) - eventTime(wrRise) >= 1);
  }
}

// ---------------------------------------------------------------------------
// HVPP-05: DS8160 Table 32-7 timing assertions (real >=1 us phases)
// ---------------------------------------------------------------------------
TEST_CASE(hvpp05_ds8160_table_32_7_timing_assertions) {
  // Representative program sequence with custom commit BS bits, then
  // EEPROM pageLoad LOW and fuse commits.
  Session s = preparedPp(true);
  uint8_t stack[32];
  const uint8_t def[32] = {
      0x0e, 0x1e, 0x0f, 0x1f, 0x2e, 0x3e, 0x2f, 0x3f,
      0x4e, 0x5e, 0x4f, 0x5f, 0x6e, 0x7e, 0x6f, 0x7f,
      0x66, 0x76, 0x67, 0x77, 0x6a, 0x7a, 0x6b, 0x7b,
      0xbe, 0xfd, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00};
  for (int i = 0; i < 32; i++) stack[i] = def[i];
  stack[HVPP_OP_COMMIT_DATA + HVPP_BS_LOW] = 0x76;
  uploadStack(s, 0x80, stack);

  hosthal::clearEvents();
  std::vector<uint8_t> out = sendPp(
      s, 0x81, {CMD_PROGRAM_FLASH_PP, 0x00, 0x02, 0x81, 5, 0x11, 0x22});
  expectResp(out, 0x81, CMD_PROGRAM_FLASH_PP, STATUS_CMD_OK);

  const std::vector<hosthal::Event>& ev = hosthal::events();
  // XTAL1 load cycle timing (tDVXH >=67 ns, tXHXL >=150 ns, tXLXH >=200 ns,
  // tXLDX >=67 ns): 1 us virtual phases.
  const std::vector<int> rises = xtalRises();
  CHECK(!rises.empty());
  for (size_t i = 0; i < rises.size(); i++) {
    const int r = rises[i];
    // Delay(1) immediately before XTAL1 high guarantees data/control setup.
    CHECK(r >= 1);
    if (r >= 1) {
      CHECK(ev[r - 1].type == hosthal::EventType::DelayUs);
      CHECK_EQ((int)ev[r - 1].a, 1);
      CHECK(ev[r].time_us - ev[r - 2].time_us >= 1);
    }
    int f = -1;
    for (int k = r + 1; k < (int)ev.size(); k++) {
      if (ev[k].type == hosthal::EventType::PortWrite &&
          ev[k].a == logicalPin(kLpXtal).port &&
          (ev[k].b & logicalPin(kLpXtal).mask) == 0) {
        f = k;
        break;
      }
    }
    CHECK(f > r);
    if (f > r) {
      // XTAL1 high width >=150 ns: >=1 us real virtual delay.
      CHECK(ev[f].time_us - ev[r].time_us >= 1);
      // XTAL1 low/hold before next operation >=1 us.
      CHECK(f + 1 < (int)ev.size());
      if (f + 1 < (int)ev.size()) {
        CHECK(ev[f + 1].type == hosthal::EventType::DelayUs);
        CHECK_EQ((int)ev[f + 1].a, 1);
      }
    }
  }

  // PAGEL HIGH page latch (flash pageLoad HIGH): BS valid >=1 us before
  // PAGEL high (tBVPH), PAGEL high width >=1 us >=150 ns (tPHPL), PAGEL low
  // to next WR low >=1 us >=67 ns (tPLWL), BSBS hold after PAGEL low
  // >=1 us >=67 ns (tPLBX).
  const int pagelRise = findPinEdge(kLpPagel, true, 0, ev.size(), false);
  const int pagelFall = findPinEdge(kLpPagel, false, (size_t)pagelRise + 1,
                                    ev.size(), true);
  CHECK(pagelRise >= 0);
  CHECK(pagelFall > pagelRise);
  // Setup delay before the phase that raises PAGEL (>=1 us BS setup).
  int pagelSetupDelay = -1;
  for (int k = pagelRise - 1; k >= 0; k--) {
    if (ev[k].type == hosthal::EventType::DelayUs && ev[k].a == 1) {
      pagelSetupDelay = k;
      break;
    }
  }
  CHECK(pagelSetupDelay >= 0);
  if (pagelSetupDelay >= 0) {
    CHECK(eventTime(pagelRise) - eventTime(pagelSetupDelay) >= 1);
  }
  CHECK(eventTime(pagelFall) - eventTime(pagelRise) >= 1);
  // PAGEL release phase holds BS2=1; BS2 changes to kDone only after delay.
  const int bs2Fall = findPinEdge(kLpBs2, false, (size_t)pagelFall + 1,
                                  ev.size(), true);
  CHECK(bs2Fall > pagelFall);
  CHECK(eventTime(bs2Fall) - eventTime(pagelFall) >= 1);

  // WR commit with custom commit BS1=1 (differs from kDone BS1=0):
  // BS1 valid >=1 us before WR low (tBVWL), WR low width >=1 us >=150 ns
  // (tWLWH), BS1 held after WR low until after WR high + hold (tWLBX),
  // PAGEL low to WR low >=1 us >=67 ns (tPLWL).
  const int wrFall = findPinEdge(kLpWr, false, 0, ev.size(), true);
  const int wrRise = findPinEdge(kLpWr, true, (size_t)wrFall + 1, ev.size(), false);
  CHECK(wrFall >= 0);
  CHECK(wrRise > wrFall);
  CHECK(eventTime(wrRise) - eventTime(wrFall) >= 1);  // >=150 ns width
  CHECK(eventTime(wrFall) - eventTime(pagelFall) >= 1);  // PAGEL low -> WR low
  CHECK_EQ((int)levelAt(wrFall, kLpBs1), 1);
  CHECK_EQ((int)levelAt(wrRise, kLpBs1), 1);  // held through WR high
  const int bs1Fall = findPinEdge(kLpBs1, false, (size_t)wrRise + 1,
                                  ev.size(), true);
  CHECK(bs1Fall > wrRise);
  CHECK(eventTime(bs1Fall) - eventTime(wrFall) >= 2);  // hold >=67 ns

  // EEPROM pageLoad LOW: PAGEL high width, BS1 (changed from 1 at kPageLoad
  // low 0xbe to 0 at kDone low 0x6e) held >=1 us after PAGEL low (tPLBX).
  Session e = preparedPp(true);
  hosthal::clearEvents();
  out = sendPp(
      e, 0x82, {CMD_PROGRAM_EEPROM_PP, 0x00, 0x01, 0x81, 5, 0x5A});
  expectResp(out, 0x82, CMD_PROGRAM_EEPROM_PP, STATUS_CMD_OK);
  const std::vector<hosthal::Event>& eev = hosthal::events();
  const int ePagelRise = findPinEdge(kLpPagel, true, 0, eev.size(), false);
  const int ePagelFall = findPinEdge(kLpPagel, false, (size_t)ePagelRise + 1,
                                      eev.size(), true);
  CHECK(ePagelRise >= 0);
  CHECK(ePagelFall > ePagelRise);
  CHECK(eventTime(ePagelFall) - eventTime(ePagelRise) >= 1);
  const int eBs1Fall = findPinEdge(kLpBs1, false, (size_t)ePagelFall + 1,
                                    eev.size(), true);
  CHECK(eBs1Fall > ePagelFall);
  CHECK(eventTime(eBs1Fall) - eventTime(ePagelFall) >= 1);
  const int eWrFall = findPinEdge(kLpWr, false, 0, eev.size(), true);
  CHECK(eWrFall > ePagelFall);
  CHECK(eventTime(eWrFall) - eventTime(ePagelFall) >= 1);  // tPLWL

  // Fuse commits low/high/ext/ext2: WR low width >=1 us, BS pattern and hold.
  const uint8_t fusePattern[4] = {0x66, 0x76, 0x67, 0x77};
  for (uint8_t fuse = 0; fuse < 4; fuse++) {
    Session f = preparedPp(true);
    hosthal::clearEvents();
    out = sendPp(
        f, (uint8_t)(0x83 + fuse), {CMD_PROGRAM_FUSE_PP, fuse, 0x5A, 0, 5});
    expectResp(out, (uint8_t)(0x83 + fuse), CMD_PROGRAM_FUSE_PP,
                         STATUS_CMD_OK);
    const std::vector<hosthal::Event>& fev = hosthal::events();
    const int fwrFall = findPinEdge(kLpWr, false, 0, fev.size(), true);
    const int fwrRise = findPinEdge(kLpWr, true, (size_t)fwrFall + 1,
                                    fev.size(), false);
    CHECK(fwrFall >= 0);
    CHECK(fwrRise > fwrFall);
    CHECK(eventTime(fwrRise) - eventTime(fwrFall) >= 1);  // >=150 ns width
    const Levels exp = levelsOf(fusePattern[fuse]);
    CHECK_EQ((int)levelAt(fwrFall, kLpBs2), (int)exp.bs2);
    CHECK_EQ((int)levelAt(fwrFall, kLpBs1), (int)exp.bs1);
    // Hold BS through WR high, then restore idle BS=00.
    CHECK_EQ((int)levelAt(fwrRise, kLpBs2), (int)exp.bs2);
    CHECK_EQ((int)levelAt(fwrRise, kLpBs1), (int)exp.bs1);
    CHECK_EQ((int)levelAt((int)fev.size(), kLpBs2), 0);
    CHECK_EQ((int)levelAt((int)fev.size(), kLpBs1), 0);
  }

  // readByte: OE low to tri-state high spans >=1 us access wait (tOLDV
  // <=250 ns), data sampled after real delay, tOHDZ tri-state wait >=1 us
  // before next control change, and DATA bus restored output/idle after.
  Session r = preparedPp(true);
  driveDataBus(0x5A);
  hosthal::clearEvents();
  const uint8_t val = readByte(r, HVPP_BS_LOW);
  CHECK_EQ((int)val, 0x5A);
  const std::vector<hosthal::Event>& rev = hosthal::events();
  const int oeLow = findPinWrite(kLpOe, false);
  const int oeHigh = findPinWrite(kLpOe, true, (size_t)oeLow + 1);
  CHECK(oeLow >= 0);
  CHECK(oeHigh > oeLow);
  CHECK(rev[oeHigh].time_us - rev[oeLow].time_us >= 2);  // setup + access
  CHECK_EQ(countDelayUsRange(1, (size_t)oeLow + 1, (size_t)oeHigh), 2);
  // tOHDZ: >=1 us release settle after OE high before the next phase writes
  // new control levels (target tri-state within 250 ns).
  const int ohDelay = findDelayUsAt(1, (size_t)oeHigh + 1, rev.size());
  CHECK(ohDelay > oeHigh);
  if (ohDelay > oeHigh) {
    int nextPhaseWrite = -1;
    for (int k = ohDelay + 1; k < (int)rev.size(); k++) {
      if (rev[k].type == hosthal::EventType::PortWrite) {
        nextPhaseWrite = k;
        break;
      }
    }
    CHECK(nextPhaseWrite > ohDelay);
    if (nextPhaseWrite > ohDelay) {
      CHECK(rev[nextPhaseWrite].time_us - rev[oeHigh].time_us >= 1);
    }
  }
}

// ---------------------------------------------------------------------------
// HVPP-06: generic alternate entry + VCC capability handling
// ---------------------------------------------------------------------------
TEST_CASE(hvpp06_alternate_entry_parameter_capability_and_sequence) {
  // Parameter set/get validation.
  Session p = fresh();
  std::vector<uint8_t> out =
      sendPp(p, 0x90, {CMD_GET_PARAMETER, PARAM_HVPP_ENTRY_ALT});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK, 0}));
  out = sendPp(p, 0x91, {CMD_SET_PARAMETER, PARAM_HVPP_ENTRY_ALT, 2});
  expectResp(out, 0x91, CMD_SET_PARAMETER, STATUS_CMD_FAILED);
  CHECK_EQ((int)p.hvppAltEntry, 0);
  out = sendPp(p, 0x92, {CMD_SET_PARAMETER, PARAM_HVPP_ENTRY_ALT, 1});
  expectResp(out, 0x92, CMD_SET_PARAMETER, STATUS_CMD_OK);
  out = sendPp(p, 0x93, {CMD_GET_PARAMETER, PARAM_HVPP_ENTRY_ALT});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK, 1}));

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  // Shield drives ZIF VCC (drivesVcc): alternate DS8160 31.6.1 sequence.
  Session s = fresh();
  s.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::clearEvents();
  driveRdy(true);
  out = sendPp(s, 0x94, {CMD_SET_PARAMETER, PARAM_HVPP_ENTRY_ALT, 1});
  expectResp(out, 0x94, CMD_SET_PARAMETER, STATUS_CMD_OK);
  hosthal::clearEvents();
  out = sendPp(
      s, 0x95, {CMD_ENTER_PROGMODE_PP, 10, 0, 6, 0, 0, 0, 0});
  expectResp(out, 0x95, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_HVPP);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  // No XTAL1 entry pulses in alternate entry.
  CHECK_EQ((size_t)xtalRises().size(), (size_t)0);
  const int vccHigh = cmdtest::findPortWrite(HAL_PORTL, 0x08, 0x08);
  const int vccLow = cmdtest::findPortWrite(HAL_PORTL, 0x08, 0x00);
  const int hvOn = findDigitalWriteAt(HVxP_ON_12V, HAL_LOW);
  CHECK(vccLow >= 0);
  CHECK(vccHigh > vccLow);
  CHECK(hvOn > vccHigh);
  // VCC and +12 V to RESET applied together (no delay between them).
  CHECK(ev[hvOn - 1].type == hosthal::EventType::PortWrite ||
        ev[hvOn - 1].type == hosthal::EventType::DigitalWrite);
  bool delayBetween = false;
  for (int i = vccHigh + 1; i < hvOn; i++) {
    if (ev[i].type == hosthal::EventType::DelayUs ||
        ev[i].type == hosthal::EventType::DelayMs) {
      delayBetween = true;
    }
  }
  CHECK(!delayBetween);
  CHECK_EQ((int)ev[hvOn].time_us, (int)ev[vccHigh].time_us);
  // Prog_enable=0000 controls (kInit 0x00) and DATA tri-stated at HV.
  expectLevelsAt(hvOn, 0x00);
  for (int i = 0; i < 8; i++) {
    CHECK(!ddrBitAt(hvOn, (uint8_t)(kLpData0 + i)));
  }
  // >=100 us wait after HV/VCC application before kDone idle controls.
  int nextControl = -1;
  for (int i = hvOn + 1; i < (int)ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::PortWrite &&
        ev[i].a == HAL_PORTK) {
      nextControl = i;
      break;
    }
  }
  CHECK(nextControl > hvOn);
  CHECK(ev[nextControl].time_us - ev[hvOn].time_us >= 100);
  expectLevelsNow(0x6e);
  out = sendPp(s, 0x96, {CMD_LEAVE_PROGMODE_PP, 0, 0});
  expectResp(out, 0x96, CMD_LEAVE_PROGMODE_PP, STATUS_CMD_OK);
#else
  // Bare default without optional VCC switch: permanent external VCC;
  // alternate entry is rejected before any pin activity (documented host
  // workaround: optional D3/PE5 switch or set CKSEL=0000 via ISP/JTAG).
  Session s = fresh();
  s.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::clearEvents();
  driveRdy(true);
  out = sendPp(s, 0x94, {CMD_SET_PARAMETER, PARAM_HVPP_ENTRY_ALT, 1});
  expectResp(out, 0x94, CMD_SET_PARAMETER, STATUS_CMD_OK);
  hosthal::clearEvents();
  out = sendPp(
      s, 0x95, {CMD_ENTER_PROGMODE_PP, 10, 0, 6, 0, 0, 0, 0});
  expectResp(out, 0x95, CMD_ENTER_PROGMODE_PP, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_ENTER_PROGMODE_PP);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK(!cmdtest::hasHardwareActivity());
  // Normal entry (selector back to 0) still works unchanged.
  out = sendPp(s, 0x96, {CMD_SET_PARAMETER, PARAM_HVPP_ENTRY_ALT, 0});
  expectResp(out, 0x96, CMD_SET_PARAMETER, STATUS_CMD_OK);
  hosthal::clearEvents();
  out = sendPp(
      s, 0x97, {CMD_ENTER_PROGMODE_PP, 0, 0, 6, 0, 0, 0, 0});
  expectResp(out, 0x97, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_HVPP);
  CHECK(!xtalRises().empty());  // normal path still pulses 6 XTAL cycles
  CHECK_EQ((int)xtalRises().size(), 6);
#endif
}

// ---------------------------------------------------------------------------
// HVPP-07: extended address byte for >64 KiB parts
// ---------------------------------------------------------------------------
namespace {

bool isAddressExt(const XtalOp& op, uint8_t value) {
  return !op.xa1 && !op.xa0 && op.bs2 && !op.bs1 && op.data == value;
}
bool isAddrLow(const XtalOp& op, uint8_t value) {
  return !op.xa1 && !op.xa0 && !op.bs2 && !op.bs1 && op.data == value;
}
bool isAddrHigh(const XtalOp& op, uint8_t value) {
  return !op.xa1 && !op.xa0 && !op.bs2 && op.bs1 && op.data == value;
}

}  // namespace

TEST_CASE(hvpp07_extended_address_byte_loads_and_reloads) {
  // Flash read above 64 KiB (bit31 flag set): ext byte 0x01 loaded through
  // kLoadAddr EXT, high byte cached per 256-word page, ext reloaded when
  // crossing a 64 KiB word window.
  Session s = preparedPp(true);
  driveDataBus(0x5A);
  CHECK(sendPp(s, 0x100, {CMD_LOAD_ADDRESS, 0x80, 0x01, 0x00, 0xFE}).size() > 0);
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      sendPp(s, 0x101, {CMD_READ_FLASH_PP, 0x00, 0x08});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_FLASH_PP, STATUS_CMD_OK,
                                       0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A,
                                       STATUS_CMD_OK}));
  CHECK_EQ(s.STKP_address, (uint32_t)0x80010102);  // bit31 flag preserved
  std::vector<int> ops = xtalRises();
  CHECK_EQ((size_t)ops.size(), (size_t)8);
  if (ops.size() == 8) {
    CHECK(isCommand(decodeXtalOp(ops[0]), 0x02));
    CHECK(isAddressExt(decodeXtalOp(ops[1]), 0x01));
    CHECK(isAddrHigh(decodeXtalOp(ops[2]), 0x00));
    CHECK(isAddrLow(decodeXtalOp(ops[3]), 0xFE));
    CHECK(isAddrLow(decodeXtalOp(ops[4]), 0xFF));
    CHECK(isAddrHigh(decodeXtalOp(ops[5]), 0x01));
    CHECK(isAddrLow(decodeXtalOp(ops[6]), 0x00));
    CHECK(isAddrLow(decodeXtalOp(ops[7]), 0x01));
  }

  // Crossing the 0x1FFFF -> 0x20000 word window reloads the ext byte 0x01 ->
  // 0x02 and the high byte 0xFF -> 0x00.
  Session s2 = preparedPp(true);
  driveDataBus(0x3C);
  CHECK(sendPp(s2, 0x102, {CMD_LOAD_ADDRESS, 0x80, 0x01, 0xFF, 0xFF}).size() > 0);
  hosthal::clearEvents();
  out = sendPp(s2, 0x103, {CMD_READ_FLASH_PP, 0x00, 0x04});
  CHECK_EQ((int)testutil::frameBody(out)[1], (int)STATUS_CMD_OK);
  CHECK_EQ(s2.STKP_address, (uint32_t)0x80020001);
  ops = xtalRises();
  CHECK_EQ((size_t)ops.size(), (size_t)7);
  if (ops.size() == 7) {
    CHECK(isCommand(decodeXtalOp(ops[0]), 0x02));
    CHECK(isAddressExt(decodeXtalOp(ops[1]), 0x01));
    CHECK(isAddrHigh(decodeXtalOp(ops[2]), 0xFF));
    CHECK(isAddrLow(decodeXtalOp(ops[3]), 0xFF));
    CHECK(isAddressExt(decodeXtalOp(ops[4]), 0x02));
    CHECK(isAddrHigh(decodeXtalOp(ops[5]), 0x00));
    CHECK(isAddrLow(decodeXtalOp(ops[6]), 0x00));
  }

  // Flash page programming above 64 KiB loads ext byte before low/data and
  // uses the page start address for commit high while preserving bit31.
  Session s3 = preparedPp(true);
  CHECK(sendPp(s3, 0x104, {CMD_LOAD_ADDRESS, 0x80, 0x02, 0x00, 0x00}).size() > 0);
  hosthal::clearEvents();
  out = sendPp(s3, 0x105, {CMD_PROGRAM_FLASH_PP, 0x00, 0x04, 0x81, 5,
                                   0x11, 0x22, 0x33, 0x44});
  expectResp(out, 0x105, CMD_PROGRAM_FLASH_PP, STATUS_CMD_OK);
  CHECK_EQ(s3.STKP_address, (uint32_t)0x80020002);
  ops = xtalRises();
  CHECK_EQ((size_t)ops.size(), (size_t)10);
  if (ops.size() == 10) {
    CHECK(isCommand(decodeXtalOp(ops[0]), 0x10));
    CHECK(isAddressExt(decodeXtalOp(ops[1]), 0x02));
    CHECK(isAddrLow(decodeXtalOp(ops[2]), 0x00));
    CHECK(isData(decodeXtalOp(ops[3]), 0x11, false));
    CHECK(isData(decodeXtalOp(ops[4]), 0x22, true));
    CHECK(isAddrLow(decodeXtalOp(ops[5]), 0x01));
    CHECK(isData(decodeXtalOp(ops[6]), 0x33, false));
    CHECK(isData(decodeXtalOp(ops[7]), 0x44, true));
    CHECK(isAddrHigh(decodeXtalOp(ops[8]), 0x00));
    CHECK(isCommand(decodeXtalOp(ops[9]), 0x00));
  }

  // EEPROM read/write above 64 KiB.
  Session s4 = preparedPp(true);
  driveDataBus(0x6C);
  CHECK(sendPp(s4, 0x106, {CMD_LOAD_ADDRESS, 0x80, 0x01, 0xFF, 0xFF}).size() > 0);
  hosthal::clearEvents();
  out = sendPp(s4, 0x107, {CMD_READ_EEPROM_PP, 0x00, 0x02});
  CHECK_EQ((int)testutil::frameBody(out)[1], (int)STATUS_CMD_OK);
  CHECK_EQ(s4.STKP_address, (uint32_t)0x80020001);
  ops = xtalRises();
  CHECK_EQ((size_t)ops.size(), (size_t)7);
  if (ops.size() == 7) {
    CHECK(isCommand(decodeXtalOp(ops[0]), 0x03));
    CHECK(isAddressExt(decodeXtalOp(ops[1]), 0x01));
    CHECK(isAddrHigh(decodeXtalOp(ops[2]), 0xFF));
    CHECK(isAddrLow(decodeXtalOp(ops[3]), 0xFF));
    CHECK(isAddressExt(decodeXtalOp(ops[4]), 0x02));
    CHECK(isAddrHigh(decodeXtalOp(ops[5]), 0x00));
    CHECK(isAddrLow(decodeXtalOp(ops[6]), 0x00));
  }

  Session s5 = preparedPp(true);
  CHECK(sendPp(s5, 0x108, {CMD_LOAD_ADDRESS, 0x80, 0x01, 0x00, 0x10}).size() > 0);
  hosthal::clearEvents();
  out = sendPp(s5, 0x109, {CMD_PROGRAM_EEPROM_PP, 0x00, 0x02, 0x81, 5,
                                   0x5A, 0xA5});
  expectResp(out, 0x109, CMD_PROGRAM_EEPROM_PP, STATUS_CMD_OK);
  CHECK_EQ(s5.STKP_address, (uint32_t)0x80010012);
  ops = xtalRises();
  CHECK_EQ((size_t)ops.size(), (size_t)8);
  if (ops.size() == 8) {
    CHECK(isCommand(decodeXtalOp(ops[0]), 0x11));
    CHECK(isAddressExt(decodeXtalOp(ops[1]), 0x01));
    CHECK(isAddrHigh(decodeXtalOp(ops[2]), 0x00));
    CHECK(isAddrLow(decodeXtalOp(ops[3]), 0x10));
    CHECK(isData(decodeXtalOp(ops[4]), 0x5A, false));
    CHECK(isAddrLow(decodeXtalOp(ops[5]), 0x11));
    CHECK(isData(decodeXtalOp(ops[6]), 0xA5, false));
    CHECK(isCommand(decodeXtalOp(ops[7]), 0x00));
  }

  // <=64 KiB (bit31 clear) keeps the existing script without ext loads.
  Session s6 = preparedPp(true);
  driveDataBus(0x24);
  CHECK(sendPp(s6, 0x10A, {CMD_LOAD_ADDRESS, 0x00, 0x00, 0xF0, 0x00}).size() > 0);
  hosthal::clearEvents();
  out = sendPp(s6, 0x10B, {CMD_READ_FLASH_PP, 0x00, 0x04});
  CHECK_EQ((int)testutil::frameBody(out)[1], (int)STATUS_CMD_OK);
  ops = xtalRises();
  CHECK_EQ((size_t)ops.size(), (size_t)4);
  if (ops.size() == 4) {
    CHECK(isCommand(decodeXtalOp(ops[0]), 0x02));
    CHECK(isAddrHigh(decodeXtalOp(ops[1]), 0xF0));
    CHECK(isAddrLow(decodeXtalOp(ops[2]), 0x00));
    CHECK(isAddrLow(decodeXtalOp(ops[3]), 0x01));
  }
  // No ext selector loads anywhere in the <=64 KiB trace.
  for (int idx : ops) {
    const XtalOp op = decodeXtalOp(idx);
    if (!op.xa1 && !op.xa0) CHECK(!(op.bs2 && !op.bs1));
  }
}

// ---------------------------------------------------------------------------
// HVPP-08: fuse program/read address ext2 support
// ---------------------------------------------------------------------------
TEST_CASE(hvpp08_fuse_ext2_program_and_read_selectors) {
  // Program fuse addresses 0..3: BS2/BS1 selectors 00/01/10/11.
  const uint8_t progPattern[4] = {0x66, 0x76, 0x67, 0x77};
  const bool progBs2[4] = {false, false, true, true};
  const bool progBs1[4] = {false, true, false, true};
  for (uint8_t fuse = 0; fuse < 4; fuse++) {
    Session s = preparedPp(true);
    hosthal::clearEvents();
    std::vector<uint8_t> out = sendPp(
        s, (uint8_t)(0x110 + fuse),
        {CMD_PROGRAM_FUSE_PP, fuse, (uint8_t)(0xA0 + fuse), 0, 5});
    expectResp(out, (uint8_t)(0x110 + fuse), CMD_PROGRAM_FUSE_PP,
                         STATUS_CMD_OK);
    const int wrLow = findPinWrite(kLpWr, false);
    CHECK(wrLow >= 0);
    const int settle = findDelayUsAt(1, (size_t)wrLow + 1);
    CHECK(settle > wrLow);
    if (settle > wrLow) expectLevelsAt(settle, progPattern[fuse]);
    CHECK_EQ((int)levelAt(wrLow + 1, kLpBs2), (int)progBs2[fuse]);
    CHECK_EQ((int)levelAt(wrLow + 1, kLpBs1), (int)progBs1[fuse]);
    const int wrHigh = findPinWrite(kLpWr, true, (size_t)wrLow + 1);
    CHECK(wrHigh > wrLow);
    // Final restored idle state.
    expectLevelsNow(0x6e);
  }

  // Read fuse addresses 0..2: verified m64 read table low=00, high=11,
  // ext=10; final idle restored and data bus cleaned up to output/idle 0.
  // Classic AVR HVPP has no documented fourth (ext2) fuse-read selector:
  // index 3 is rejected with STATUS_CMD_FAILED and no pin activity rather
  // than aliasing the lock-bit selector (lock uses CMD_READ_LOCK_PP).
  const uint8_t readPattern[3] = {0x6a, 0x7b, 0x6b};
  for (uint8_t fuse = 0; fuse < 3; fuse++) {
    Session s = preparedPp(true);
    const uint8_t value = (uint8_t)(0x20 + fuse);
    driveDataBus(value);
    hosthal::clearEvents();
    std::vector<uint8_t> out =
        sendPp(s, (uint8_t)(0x120 + fuse), {CMD_READ_FUSE_PP, fuse});
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{CMD_READ_FUSE_PP, STATUS_CMD_OK,
                                         value}));
    const int oeLow = findPinWrite(kLpOe, false);
    CHECK(oeLow >= 0);
    const int settle = findDelayUsAt(1, (size_t)oeLow + 1);
    CHECK(settle > oeLow);
    if (settle > oeLow) expectLevelsAt(settle, readPattern[fuse]);
    expectLevelsNow(0x6e);
    for (int i = 0; i < 8; i++) {
      CHECK(ddrBitAt((int)hosthal::events().size(),
                     (uint8_t)(kLpData0 + i)));
    }
  }
  {
    // Address 3 (unsupported ext2 read) is rejected before any pin activity,
    // even when no legacy device parameters were loaded.
    Session r = preparedPp(true);
    expectFailedNoActivity(r, 0x12F, {CMD_READ_FUSE_PP, 3}, CMD_READ_FUSE_PP);
  }

  // Legacy device-parameter fuse count bounds program ext2 and read index 3
  // (fuseBytes=3 -> index 3 rejected with no activity).
  Session l = fresh();
  l.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::clearEvents();
  driveRdy(true);
  // CMD_SET_DEVICE_PARAMETERS body: deviceCode,rev,progType,parMode,polling,
  // selfTimed,lockBytes,fuseBytes,... 20 parameter bytes.
  std::vector<uint8_t> dev(21, 0);
  dev[0] = CMD_SET_DEVICE_PARAMETERS;
  dev[1 + 2] = 0;  // progType serial+parallel
  dev[1 + 3] = 1;  // parMode full parallel
  dev[1 + 6] = 1;  // lock bytes present
  dev[1 + 7] = 3;  // fuse bytes = 3 (low/high/ext only)
  std::vector<uint8_t> out = sendPp(l, 0x130, dev);
  expectResp(out, 0x130, CMD_SET_DEVICE_PARAMETERS, STATUS_CMD_OK);
  out = sendPp(l, 0x131, {CMD_ENTER_PROGMODE_PP, 0, 0, 6, 0, 0, 0, 0});
  expectResp(out, 0x131, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  expectFailedNoActivity(l, 0xD2, {CMD_PROGRAM_FUSE_PP, 3, 0x5A, 0, 5},
                         CMD_PROGRAM_FUSE_PP);
  expectFailedNoActivity(l, 0xD3, {CMD_READ_FUSE_PP, 3}, CMD_READ_FUSE_PP);
}

// ---------------------------------------------------------------------------
// HVPP-09: readByte data-bus cleanup
// ---------------------------------------------------------------------------
TEST_CASE(hvpp09_read_byte_restores_data_bus_output_idle) {
  Session s = preparedPp(true);
  driveDataBus(0xA5);
  hosthal::clearEvents();
  const uint8_t val = readByte(s, HVPP_BS_LOW);
  CHECK_EQ((int)val, 0xA5);
  const int end = (int)hosthal::events().size();
  for (int i = 0; i < 8; i++) {
    CHECK(ddrBitAt(end, (uint8_t)(kLpData0 + i)));
  }
  CHECK_EQ((int)dataBusAt(end), 0);
  CHECK_EQ((int)levelAt(end, kLpOe), 1);

  // Command-level read also leaves DATA output idle and value response intact.
  Session c = preparedPp(true);
  driveDataBus(0x3F);
  hosthal::clearEvents();
  std::vector<uint8_t> out = sendPp(c, 0x140, {CMD_READ_LOCK_PP, 0});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_LOCK_PP, STATUS_CMD_OK, 0x3F}));
  const int cend = (int)hosthal::events().size();
  for (int i = 0; i < 8; i++) {
    CHECK(ddrBitAt(cend, (uint8_t)(kLpData0 + i)));
  }
  CHECK_EQ((int)dataBusAt(cend), 0);
}

// ---------------------------------------------------------------------------
// HVPP-10: entry pin state / contention / RDY hardening
// ---------------------------------------------------------------------------
TEST_CASE(hvpp10_entry_pin_state_data_tristate_rdy_input_and_abort) {
  Session s = fresh();
  s.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::clearEvents();
  driveRdy(true);
  std::vector<uint8_t> out = sendPp(
      s, 0x150, {CMD_ENTER_PROGMODE_PP, 0, 0, 6, 0, 0, 0, 0});
  expectResp(out, 0x150, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  const int hvOn = findHvOnIndex();
  CHECK(hvOn >= 0);
  // At HV application: DATA bus high-Z (tri-state, no contention with a
  // target that may drive during OE low from kInit=0x00), controls at kInit,
  // and RDY is always an input with no pull-up (never driven).
  for (int i = 0; i < 8; i++) {
    CHECK(!ddrBitAt(hvOn, (uint8_t)(kLpData0 + i)));
  }
  expectLevelsAt(hvOn, 0x00);
  CHECK(!ddrBitAt(hvOn, kLpRdy));
  CHECK(!portBitAt(hvOn, kLpRdy));
  const int end = (int)ev.size();
  CHECK(!ddrBitAt(end, kLpRdy));
  CHECK(!portBitAt(end, kLpRdy));
  // No event ever drives RDY as output or enables its pull-up.
  for (const hosthal::Event& e : ev) {
    if ((e.type == hosthal::EventType::DdrWrite ||
         e.type == hosthal::EventType::PortWrite)) {
      PinRef rdy = logicalPin(kLpRdy);
      if (e.a == rdy.port) {
        if (e.type == hosthal::EventType::DdrWrite) {
          CHECK_EQ((int)(e.b & rdy.mask), 0);
        }
      }
    }
  }
  // Reset driver non-overlap protection unchanged: D39 and D40 never both high.
  for (const hosthal::Event& e : ev) {
    if (e.type == hosthal::EventType::PortWrite && e.a == HAL_PORTG) {
      CHECK((e.b & 0x06) != 0x06);
    }
  }
  // After entry DATA bus restored output idle, controls kDone.
  CHECK_EQ((int)dataBusAt(end), 0);
  expectLevelsAt(end, 0x6e);
}

// ---------------------------------------------------------------------------
// HVPP-11: STK600 serial-dialect PP parity + emulatable general commands
// ---------------------------------------------------------------------------
TEST_CASE(hvpp11_stk600_serial_dialect_pp_parity_and_general_commands) {
  // Apply the STK600 host parameter/command set (AVR079) and verify the PP
  // command bytes/responses match stk500pp exactly.
  Session b = fresh();
  b.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::clearEvents();
  driveRdy(true);

  // STK600 general parameter/command coverage on session b:
  std::vector<uint8_t> out =
      sendPp(b, 0x160, {CMD_SIGN_ON});
  CHECK(testutil::frameIsValid(out));
  // Two-byte STK600 parameters (AVR079): SCK duration, AREF0/1, CLOCK_CONF,
  // RC/EC table revisions.
  out = sendPp(b, 0x161, {CMD_SET_PARAMETER, PARAM2_SCK_DURATION, 0x00, 0x7F});
  expectResp(out, 0x161, CMD_SET_PARAMETER, STATUS_CMD_OK);
  out = sendPp(b, 0x162, {CMD_SET_PARAMETER, PARAM2_AREF0, 0x01, 0xC2});
  expectResp(out, 0x162, CMD_SET_PARAMETER, STATUS_CMD_OK);
  out = sendPp(b, 0x163, {CMD_SET_PARAMETER, PARAM2_AREF1, 0x02, 0x26});
  expectResp(out, 0x163, CMD_SET_PARAMETER, STATUS_CMD_OK);
  out = sendPp(b, 0x164, {CMD_SET_PARAMETER, PARAM2_CLOCK_CONF, 0xB0, 0x00});
  expectResp(out, 0x164, CMD_SET_PARAMETER, STATUS_CMD_OK);
  out = sendPp(b, 0x165, {CMD_GET_PARAMETER, PARAM2_AREF0});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK, 0x01, 0xC2}));
  // Out-of-range AVR079 parameters rejected unchanged.
  out = sendPp(b, 0x166, {CMD_SET_PARAMETER, PARAM2_AREF0, 0x02, 0x27});
  expectResp(out, 0x166, CMD_SET_PARAMETER, STATUS_CMD_FAILED);
  out = sendPp(b, 0x167, {CMD_SET_PARAMETER, PARAM2_SCK_DURATION, 0x10, 0x00});
  expectResp(out, 0x167, CMD_SET_PARAMETER, STATUS_CMD_FAILED);
  // 1-byte STK600 params: status, connection, discharge, reset, controller.
  out = sendPp(b, 0x168, {CMD_GET_PARAMETER, PARAM_STATUS_TGT_CONN});
  CHECK(testutil::frameIsValid(out));
  out = sendPp(b, 0x169, {CMD_CHECK_TARGET_CONNECTION});
  CHECK(testutil::frameIsValid(out));
  out = sendPp(b, 0x16A, {CMD_SET_PARAMETER, PARAM_DISCHARGEDELAY, 5});
  expectResp(out, 0x16A, CMD_SET_PARAMETER, STATUS_CMD_OK);
  out = sendPp(b, 0x16B, {CMD_GET_PARAMETER, PARAM_DISCHARGEDELAY});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK, 5}));
  out = sendPp(b, 0x16C, {CMD_SET_PARAMETER, PARAM_CONTROLLER_INIT, 0x12});
  expectResp(out, 0x16C, CMD_SET_PARAMETER, STATUS_CMD_OK);
  out = sendPp(b, 0x16D, {CMD_GET_PARAMETER, PARAM_CONTROLLER_INIT});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK, 0x12}));
  out = sendPp(b, 0x16E, {CMD_SET_PARAMETER, PARAM_RESET, 1});
  expectResp(out, 0x16E, CMD_SET_PARAMETER, STATUS_CMD_OK);
  out = sendPp(b, 0x16F, {CMD_GET_PARAMETER, PARAM_RESET});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK, 1}));
  // RC/EC ID table load commands.
  out = sendPp(b, 0x170,
      {CMD_LOAD_RC_ID_TABLE, 0x00, 0x05, 0x00, 0x02, 0x0D, 0xF1, 0x37});
  expectResp(out, 0x170, CMD_LOAD_RC_ID_TABLE, STATUS_CMD_OK);
  out = sendPp(b, 0x171,
      {CMD_LOAD_EC_ID_TABLE, 0x00, 0x04, 0x00, 0x03, 0xF1, 0x37});
  expectResp(out, 0x171, CMD_LOAD_EC_ID_TABLE, STATUS_CMD_OK);

  // Same PP command sequence for both sessions (stk500pp vs stk600pp).
  const std::vector<std::vector<uint8_t> > batch = {
      {CMD_ENTER_PROGMODE_PP, 0, 0, 6, 0, 0, 0, 0},
      {CMD_LOAD_ADDRESS, 0x00, 0x00, 0x00, 0x10},
      {CMD_PROGRAM_FLASH_PP, 0x00, 0x04, 0x81, 5, 0x11, 0x22, 0x33, 0x44},
      {CMD_READ_FLASH_PP, 0x00, 0x04},
      {CMD_PROGRAM_FUSE_PP, 3, 0x5A, 0, 5},
      {CMD_READ_FUSE_PP, 2},
      {CMD_PROGRAM_LOCK_PP, 0, 0xFC, 0, 5},
      {CMD_READ_LOCK_PP, 0},
      {CMD_READ_SIGNATURE_PP, 0},
      {CMD_READ_OSCCAL_PP, 0},
      {CMD_CHIP_ERASE_PP, 0, 5},
      {CMD_LEAVE_PROGMODE_PP, 0, 0},
  };
  Session c500 = preparedPp(true);
  Session c600 = fresh();
  c600.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::clearEvents();
  driveRdy(true);
  // stk600pp session also sets the STK600 general params before entering.
  out = sendPp(c600, 0x172, {CMD_SET_PARAMETER, PARAM2_AREF0, 0x01, 0xF4});
  expectResp(out, 0x172, CMD_SET_PARAMETER, STATUS_CMD_OK);
  out = sendPp(c600, 0x173, {CMD_SET_PARAMETER, PARAM2_SCK_DURATION, 0x00, 0x3F});
  expectResp(out, 0x173, CMD_SET_PARAMETER, STATUS_CMD_OK);

  // Compare responses and recorded hardware event traces of both sequences.
  driveDataBus(0x55);
  hosthal::clearEvents();
  std::vector<std::vector<uint8_t> > resp500;
  std::vector<std::vector<uint8_t> > resp600;

  // c500 is already in preparedPp session; run batch minus ENTER first? To
  // compare full sequence, leave c500 and re-enter through the batch.
  out = sendPp(c500, 0x174, {CMD_LEAVE_PROGMODE_PP, 0, 0});
  expectResp(out, 0x174, CMD_LEAVE_PROGMODE_PP, STATUS_CMD_OK);
  hosthal::clearEvents();
  uint8_t seq = 0x80;
  for (const auto& body : batch) {
    out = sendPp(c500, seq, body);
    CHECK(testutil::frameIsValid(out));
    resp500.push_back(testutil::frameBody(out));
    seq++;
  }
  const std::vector<hosthal::Event> ev500 = hosthal::events();

  hosthal::clearEvents();
  driveDataBus(0x55);
  seq = 0x80;
  for (const auto& body : batch) {
    out = sendPp(c600, seq, body);
    CHECK(testutil::frameIsValid(out));
    resp600.push_back(testutil::frameBody(out));
    seq++;
  }
  const std::vector<hosthal::Event> ev600 = hosthal::events();
  CHECK_EQ(resp500.size(), resp600.size());
  for (size_t i = 0; i < resp500.size() && i < resp600.size(); i++) {
    CHECK_BYTES_EQ(resp500[i], resp600[i]);
  }
  CHECK_EQ(ev500.size(), ev600.size());
  for (size_t i = 0; i < ev500.size() && i < ev600.size(); i++) {
    CHECK_EQ((int)ev500[i].type, (int)ev600[i].type);
    CHECK_EQ((int)ev500[i].a, (int)ev600[i].a);
    CHECK_EQ((int)ev500[i].b, (int)ev600[i].b);
  }

  // STK600/DS8160 HV target voltage minimum >=4.5 V enforced generically at
  // HVPP ENTER, AFTER target VCC is switched on and allowed to settle (the
  // shield VTG_PIN ADC senses the switched target rail). With the rail low
  // the handler must still perform setup/VCC switching, then reject and clean
  // up safely (not fail before VCC switching). Once the rail reads >=4.5 V,
  // entry succeeds.
  Session low = fresh();
  low.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::clearEvents();
  driveRdy(true);
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  hosthal::setAnalogValue(VTG_PIN, 0);  // VCC rail initially off/0 V
#else
  low.PARAM_VTARGET_VAL = 44;  // 4.4 V emulated
#endif
  hosthal::clearEvents();
  out = sendPp(
      low, 0x1F0, {CMD_ENTER_PROGMODE_PP, 0, 0, 6, 0, 0, 0, 0});
  expectResp(out, 0x1F0, CMD_ENTER_PROGMODE_PP, STATUS_CMD_FAILED);
  CHECK_EQ((int)low.STKError, CMD_ENTER_PROGMODE_PP);
  CHECK_EQ((int)low.progMode, (int)STK_PROGMODE_NONE);
  // VCC switching/pin setup happened before the voltage gate rejected it.
  CHECK(cmdtest::hasHardwareActivity());
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  // Failed entry cleanup: 12 V off and selected ZIF RESET pin driven low.
  CHECK_EQ((int)hosthal::pinOut(HVxP_ON_12V), (int)HAL_HIGH);
  {
    const PinRef rp = logicalPin(low.currentMCU.RESET);
    CHECK_EQ((int)(hosthal::ddrReg(rp.port) & rp.mask), (int)rp.mask);
    CHECK_EQ((int)(hosthal::portReg(rp.port) & rp.mask), 0);
  }
  hosthal::setAnalogValue(VTG_PIN, 880);  // raw/20 = 4.4 V < 4.5 V
  hosthal::clearEvents();
  out = sendPp(
      low, 0x1F0, {CMD_ENTER_PROGMODE_PP, 0, 0, 6, 0, 0, 0, 0});
  expectResp(out, 0x1F0, CMD_ENTER_PROGMODE_PP, STATUS_CMD_FAILED);
  CHECK_EQ((int)low.progMode, (int)STK_PROGMODE_NONE);
  CHECK(cmdtest::hasHardwareActivity());
  hosthal::setAnalogValue(VTG_PIN, 900);  // raw/20 = 4.5 V
#else
  // Bare failed-entry cleanup: 12 V off, D40 reset-low sink on, bus released.
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), 0x02);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTC), 0);
  low.PARAM_VTARGET_VAL = 45;
#endif
  out = sendPp(
      low, 0x1F1, {CMD_ENTER_PROGMODE_PP, 0, 0, 6, 0, 0, 0, 0});
  expectResp(out, 0x1F1, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ((int)low.progMode, (int)STK_PROGMODE_HVPP);
}
