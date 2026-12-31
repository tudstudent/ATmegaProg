/*
  test_hvpp_timing.cpp
  HVPP timing-parameter and read-loop optimization tests:
  - ENTER_PROGMODE_PP powerOffDelay/stabDelay timing and ordering (bare skips
    power-off; shield drives VCC low, delay, VCC high), reset delays, RDY wait;
  - LEAVE_PROGMODE_PP resetDelay post-delay and short-frame compatibility;
  - READ_FLASH_PP / READ_EEPROM_PP single loadCommand, cached high-address byte
    per 256-address page (first page 0xFF loaded), per-word/byte reads, data and
    address accounting unchanged.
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
using cmdtest::findPortWrite;
using cmdtest::fresh;

namespace {

inline int findDelayMs(uint32_t ms, size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayMs && ev[i].a == ms) {
      return (int)i;
    }
  }
  return -1;
}

inline int findDelayUs(uint32_t us, size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayUs && ev[i].a == us) {
      return (int)i;
    }
  }
  return -1;
}

inline int countDelayMs() {
  int n = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::DelayMs) n++;
  }
  return n;
}

inline int countDelayUs(uint32_t us, size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  int n = 0;
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayUs && ev[i].a == us) n++;
  }
  return n;
}

}  // namespace

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560

TEST_CASE(hvpp_enter_timing_bare_skips_poweroff_honors_stab) {
  Session s = fresh();
  s.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::clearEvents();
  driveRdy(true);

  // stabDelay=3, progModeDelay=9, latchCycles=6, toggleVtg=1 (no switch on
  // bare -> VCC remains external), powerOffDelay=7 (skipped because VCC
  // cannot be switched), resetDelayMs=1, resetDelayUs=5 (x10 us).
  std::vector<uint8_t> out = testutil::send(
      s, 0x70, {CMD_ENTER_PROGMODE_PP, 3, 9, 6, 1, 7, 1, 5});
  expectSimpleResponse(out, 0x70, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ((int)s.STKP_stabDelay, 3);
  CHECK_EQ((int)s.STKP_progModeDelay, 9);
  CHECK_EQ((int)s.STKP_latchCycles, 6);
  CHECK_EQ((int)s.STKP_toggleVtg, 1);
  CHECK_EQ((int)s.STKP_powerOffDelay, 7);
  CHECK_EQ((int)s.STKP_resetDelayMs, 1);
  CHECK_EQ((int)s.STKP_resetDelayUs, 5);

  const std::vector<hosthal::Event>& ev = hosthal::events();
  // Bare without optional switch cannot switch VCC (external supply stays
  // present): no powerOffDelay/VCC toggle. progModeDelay is honored after
  // successful RDY-ready entry.
  CHECK_EQ(findDelayMs(7), -1);
  // Always keep the 100 us stabilization, then add stabDelay ms when nonzero.
  const int resetLow = findPortWrite(HAL_PORTG, 0x06, 0x02);  // D40=1, D39=0
  const int stab100 = findDelayUs(100);
  const int stabMs = findDelayMs(3);
  const int firstXtal = findPinEdge(kLpXtal, true);
  CHECK(resetLow >= 0);
  CHECK(stab100 > resetLow);
  CHECK(stabMs > stab100);
  CHECK(firstXtal > stabMs);

  // HVOn after XTAL pulses with 2 us D40-off -> D39-on dead time.
  const int hvOn = findPortWrite(HAL_PORTG, 0x06, 0x04);  // D39=1, D40=0
  CHECK(hvOn > firstXtal);
  CHECK(hvOn >= 2);
  if (hvOn >= 2) {
    CHECK(ev[hvOn - 1].type == hosthal::EventType::DelayUs);
    CHECK_EQ((int)ev[hvOn - 1].a, 2);
    CHECK(ev[hvOn - 2].type == hosthal::EventType::PortWrite);
    CHECK_EQ((int)ev[hvOn - 2].a, (int)HAL_PORTG);
    CHECK_EQ((int)ev[hvOn - 2].b, 0x00);
  }
  // RSTDELAY (AVR068 Table 5-33): resetDelayMs (1 ms) then resetDelayUs*10
  // (50 us) are applied between VCC on/XTAL entry pulses and RESET high/+12 V,
  // i.e. before HVOn, not after 12 V.
  const int rstMs = findDelayMs(1);
  const int rstUs = findDelayUs(50);
  const std::vector<int> rises = xtalRises();
  CHECK(!rises.empty());
  if (!rises.empty()) CHECK(rstMs > rises.back());
  CHECK(rstUs > rstMs);
  CHECK(hvOn > rstUs);
  // Fixed 10 us post-HV settle after HVOn, then kDone idle and progModeDelay.
  const int tenUs = findDelayUs(10, (size_t)hvOn + 1);
  CHECK(tenUs > hvOn);
  const int progModeDelay = findDelayMs(9);
  CHECK(progModeDelay >= 0);
  CHECK(progModeDelay > tenUs);
  // kDone idle writes controls after HVOn and before progModeDelay.
  const int kDoneCtrl = findPortWrite(HAL_PORTC, 0x60, 0x60, (size_t)hvOn + 1);
  CHECK(kDoneCtrl > hvOn);
  CHECK(progModeDelay > kDoneCtrl);
  // Millisecond delays: stabDelay(3), resetDelayMs(1), progModeDelay(9) only;
  // powerOffDelay(7) is skipped because bare VCC cannot be switched.
  CHECK_EQ(countDelayMs(), 3);
  CHECK_EQ(findDelayMs(7), -1);

  // D39 (12 V) and D40 (sink) never high together.
  for (const hosthal::Event& e : ev) {
    if (e.type == hosthal::EventType::PortWrite && e.a == HAL_PORTG) {
      CHECK((e.b & 0x06) != 0x06);
    }
  }
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), 0x04);
}

TEST_CASE(hvpp_enter_timing_bare_zero_stab_keeps_100us_only) {
  Session s = fresh();
  s.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::clearEvents();
  driveRdy(true);

  std::vector<uint8_t> out = testutil::send(
      s, 0x71, {CMD_ENTER_PROGMODE_PP, 0, 0, 6, 0, 0, 0, 0});
  expectSimpleResponse(out, 0x71, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  const int stab100 = findDelayUs(100);
  const int firstXtal = findPinEdge(kLpXtal, true);
  CHECK(stab100 >= 0);
  CHECK(firstXtal > stab100);
  CHECK_EQ(countDelayMs(), 0);  // no stabDelay/resetDelay/powerOffDelay ms delays
}

TEST_CASE(hvpp_enter_rdy_wait_timeout_after_timing_delays) {
  Session s = fresh();
  s.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::clearEvents();
  driveRdy(false);

  // stabDelay=2, everything else zero; RDY stays low -> 50 ms RDY wait, then
  // failed entry: STATUS_CMD_FAILED (not RDY_BSY_TOUT), session NONE, safe
  // cleanup (HV off, reset held low, bus/control released).
  std::vector<uint8_t> out = testutil::send(
      s, 0x72, {CMD_ENTER_PROGMODE_PP, 2, 0, 6, 0, 0, 0, 0});
  expectSimpleResponse(out, 0x72, CMD_ENTER_PROGMODE_PP, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_ENTER_PROGMODE_PP);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  const int hvOn = findPortWrite(HAL_PORTG, 0x06, 0x04);
  CHECK(hvOn >= 0);
  // The 10 us HV-apply delay follows HVOn; the 50 ms (5000 x 10 us) RDY wait
  // follows the post-HV kDone idle and data-bus restore.
  const int first10 = findDelayUs(10, (size_t)hvOn + 1);
  CHECK(first10 > hvOn);
  CHECK_EQ(countDelayUs(10, (size_t)first10 + 1), 5000);
  // Cleanup after the timeout: 12 V off, reset sink on, all bus pins released.
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), 0x02);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTG), 0x06);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTA), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTC), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTC), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTD), 0);
  // The RDY wait kept its bounded 50 ms duration.
  CHECK_EQ(countDelayUs(10, (size_t)first10 + 1), 5000);
}

#endif  // ATMEGAPROG_FRONTEND_BARE_MEGA2560

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

TEST_CASE(hvpp_enter_timing_shield_power_off_vcc_and_stab) {
  Session s = fresh();
  s.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;  // package 10
  frontendInit();
  hosthal::clearEvents();
  driveRdy(true);

  // stabDelay=4, progModeDelay=9, latchCycles=6, toggleVtg=1,
  // powerOffDelay=2, resetDelays 0.
  std::vector<uint8_t> out = testutil::send(
      s, 0x73, {CMD_ENTER_PROGMODE_PP, 4, 9, 6, 1, 2, 0, 0});
  expectSimpleResponse(out, 0x73, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);

  const std::vector<hosthal::Event>& ev = hosthal::events();
  // Shield drives VCC (ZIF logical pin 19 -> PORTL bit 3): explicit VCC low,
  // powerOffDelay ms, then VCC high.
  const int powerOff = findDelayMs(2);
  CHECK(powerOff >= 1);
  // progModeDelay(9) is honored after successful RDY-ready entry, after the
  // HV-on edge and the post-entry kDone control/data-bus idle writes.
  const int progModeDelay = findDelayMs(9);
  CHECK(progModeDelay > powerOff);
  if (powerOff >= 1) {
    const hosthal::Event& before = ev[powerOff - 1];
    CHECK(before.type == hosthal::EventType::PortWrite);
    CHECK_EQ((int)before.a, (int)HAL_PORTL);
    CHECK_EQ((int)(before.b & 0x08), 0);  // VCC low before the delay
    CHECK((size_t)powerOff + 1 < ev.size());
    if ((size_t)powerOff + 1 < ev.size()) {
      const hosthal::Event& after = ev[powerOff + 1];
      CHECK(after.type == hosthal::EventType::PortWrite);
      CHECK_EQ((int)after.a, (int)HAL_PORTL);
      CHECK_EQ((int)(after.b & 0x08), 0x08);  // VCC high after the delay
    }
  }
  // After VCC on: 100 us stabilization, then stabDelay ms, then XTAL pulses.
  const int vccHigh = findPortWrite(HAL_PORTL, 0x08, 0x08, (size_t)powerOff + 1);
  const int stab100 = findDelayUs(100, (size_t)powerOff + 1);
  const int stabMs = findDelayMs(4, (size_t)powerOff + 1);
  const int firstXtal = findPinEdge(kLpXtal, true);
  CHECK(vccHigh > powerOff);
  CHECK(stab100 > vccHigh);
  CHECK(stabMs > stab100);
  CHECK(firstXtal > stabMs);
  // Find the last pin write before progModeDelay; it must be after the VCC
  // high edge and after all kDone control writes (post-HV idle).
  int lastPinBefore = -1;
  for (size_t i = 0; i < ev.size() && (int)i < progModeDelay; i++) {
    if (ev[i].type == hosthal::EventType::PortWrite ||
        ev[i].type == hosthal::EventType::DdrWrite ||
        ev[i].type == hosthal::EventType::DigitalWrite) {
      lastPinBefore = (int)i;
    }
  }
  CHECK(lastPinBefore > vccHigh);
  CHECK(lastPinBefore > firstXtal);
  CHECK(progModeDelay > lastPinBefore);
  // VCC remains driven high after entry.
  CHECK_EQ((int)(hosthal::portReg(HAL_PORTL) & 0x08), 0x08);

  // toggleVtg == 0: VCC is powered on once without an off pulse and
  // powerOffDelay (even if nonzero) is not applied.
  Session s2 = fresh();
  s2.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::clearEvents();
  driveRdy(true);
  out = testutil::send(s2, 0x74, {CMD_ENTER_PROGMODE_PP, 0, 0, 6, 0, 5, 0, 0});
  expectSimpleResponse(out, 0x74, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ(countDelayMs(), 0);
  CHECK_EQ(findDelayMs(5), -1);
  const int vccHigh2 = findPortWrite(HAL_PORTL, 0x08, 0x08);
  CHECK(vccHigh2 >= 0);
  CHECK_EQ(cmdtest::countBitTransitions(HAL_PORTL, 0x08, 0, (size_t)-1, false),
           1);  // single low->high edge from setup low; no off/on toggle
}

#endif  // ATMEGAPROG_FRONTEND_SHIELD

TEST_CASE(hvpp_leave_post_delay_and_short_frame) {
  const uint64_t hwDeadUs = (uint64_t)(g_frontendCaps.drivesVcc ? 0 : 2);  // bare HvOff

  // Nonzero stabDelay (byte 1) and resetDelay (byte 2): stabDelay before
  // shutdown, resetDelay after safe idle is restored.
  Session s = preparedPp(true);
  hosthal::clearEvents();
  uint64_t t0 = hosthal::nowUs();
  std::vector<uint8_t> out =
      testutil::send(s, 0x75, {CMD_LEAVE_PROGMODE_PP, 0x05, 3});
  uint64_t elapsed = hosthal::nowUs() - t0;
  expectSimpleResponse(out, 0x75, CMD_LEAVE_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ(s.newClear, true);
  const int pre = findDelayMs(5);
  const int post = findDelayMs(3);
  CHECK(pre >= 0);
  CHECK(post >= pre);
  // Stab delay precedes pin shutdown; post delay happens after all pin
  // releases with no pin activity following it.
  bool pinAfterPre = false;
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = (size_t)pre + 1; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::PortWrite ||
        ev[i].type == hosthal::EventType::DdrWrite ||
        ev[i].type == hosthal::EventType::DigitalWrite ||
        ev[i].type == hosthal::EventType::PinMode) {
      pinAfterPre = true;
    }
  }
  CHECK(pinAfterPre);
  bool pinAfter = false;
  for (size_t i = (size_t)post + 1; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::PortWrite ||
        ev[i].type == hosthal::EventType::DdrWrite ||
        ev[i].type == hosthal::EventType::DigitalWrite ||
        ev[i].type == hosthal::EventType::PinMode) {
      pinAfter = true;
    }
  }
  CHECK(!pinAfter);
  CHECK_EQ(elapsed, (uint64_t)8000 + hwDeadUs);

  // Short frame (len 1): both absent fields treated as 0, no delays.
  Session s2 = preparedPp(true);
  hosthal::clearEvents();
  t0 = hosthal::nowUs();
  out = testutil::send(s2, 0x76, {CMD_LEAVE_PROGMODE_PP});
  elapsed = hosthal::nowUs() - t0;
  expectSimpleResponse(out, 0x76, CMD_LEAVE_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ(countDelayMs(), 0);
  CHECK_EQ(elapsed, hwDeadUs);
  CHECK_EQ((int)s2.progMode, (int)STK_PROGMODE_NONE);

  // Len 2 (stabDelay byte only): stabDelay honored, resetDelay defaults 0.
  Session s3 = preparedPp(true);
  hosthal::clearEvents();
  out = testutil::send(s3, 0x77, {CMD_LEAVE_PROGMODE_PP, 0x05});
  expectSimpleResponse(out, 0x77, CMD_LEAVE_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ(countDelayMs(), 1);
  CHECK(findDelayMs(5) >= 0);
  CHECK_EQ((int)s3.progMode, (int)STK_PROGMODE_NONE);

  // Len 3 with stabDelay 0 and resetDelay 0: no delay.
  Session s4 = preparedPp(true);
  hosthal::clearEvents();
  out = testutil::send(s4, 0x78, {CMD_LEAVE_PROGMODE_PP, 0x00, 0});
  expectSimpleResponse(out, 0x78, CMD_LEAVE_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ(countDelayMs(), 0);
}

TEST_CASE(hvpp_read_flash_loads_command_once_and_caches_page) {
  Session s = preparedPp(true);
  driveDataBus(0x5A);
  CHECK(testutil::send(s, 0x80, {CMD_LOAD_ADDRESS, 0x00, 0x00, 0x00, 0xFE}).size() > 0);
  hosthal::clearEvents();

  // 4 words = 8 bytes from 0x00FE through 0x0101: crosses the 0xFF -> 0x100
  // page boundary.
  std::vector<uint8_t> out =
      testutil::send(s, 0x81, {CMD_READ_FLASH_PP, 0x00, 0x08});
  CHECK(testutil::frameIsValid(out));
  std::vector<uint8_t> body = testutil::frameBody(out);
  CHECK_EQ((size_t)body.size(), (size_t)11);
  CHECK_EQ((int)body[0], (int)CMD_READ_FLASH_PP);
  CHECK_EQ((int)body[1], (int)STATUS_CMD_OK);
  for (int i = 0; i < 8; i++) CHECK_EQ((int)body[2 + i], 0x5A);
  CHECK_EQ((int)body[10], (int)STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0x102);

  // One loadCommand(0x02) total; high address 0x00 once for page 0, then
  // reloaded to 0x01 at 0x0100; low address per word.
  std::vector<int> ops = xtalRises();
  CHECK_EQ((size_t)ops.size(), (size_t)7);
  if (ops.size() == 7) {
    CHECK(isCommand(decodeXtalOp(ops[0]), 0x02));
    CHECK(isAddress(decodeXtalOp(ops[1]), 0x00, true));
    CHECK(isAddress(decodeXtalOp(ops[2]), 0xFE, false));
    CHECK(isAddress(decodeXtalOp(ops[3]), 0xFF, false));
    CHECK(isAddress(decodeXtalOp(ops[4]), 0x01, true));
    CHECK(isAddress(decodeXtalOp(ops[5]), 0x00, false));
    CHECK(isAddress(decodeXtalOp(ops[6]), 0x01, false));
  }
  // Each byte is one readByte sequence: 8 bytes -> 8 OE-low read pulses.
  CHECK_EQ(countPinEdges(kLpOe, false), 8);

  // First page with high address 0xFF must still be loaded (sentinel must not
  // skip page 0xFF); all words in the same page load it only once.
  s = preparedPp(true);
  driveDataBus(0x33);
  CHECK(testutil::send(s, 0x82, {CMD_LOAD_ADDRESS, 0x00, 0x00, 0xFF, 0x00}).size() > 0);
  hosthal::clearEvents();
  out = testutil::send(s, 0x83, {CMD_READ_FLASH_PP, 0x00, 0x04});
  body = testutil::frameBody(out);
  CHECK_EQ((size_t)body.size(), (size_t)7);
  CHECK_EQ((int)body[1], (int)STATUS_CMD_OK);
  for (int i = 0; i < 4; i++) CHECK_EQ((int)body[2 + i], 0x33);
  CHECK_EQ((int)body[6], (int)STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0xFF02);
  ops = xtalRises();
  CHECK_EQ((size_t)ops.size(), (size_t)4);
  if (ops.size() == 4) {
    CHECK(isCommand(decodeXtalOp(ops[0]), 0x02));
    CHECK(isAddress(decodeXtalOp(ops[1]), 0xFF, true));
    CHECK(isAddress(decodeXtalOp(ops[2]), 0x00, false));
    CHECK(isAddress(decodeXtalOp(ops[3]), 0x01, false));
  }

  // Zero-size read stays a bus no-op with the original 3-byte body.
  s = preparedPp(true);
  hosthal::clearEvents();
  out = testutil::send(s, 0x84, {CMD_READ_FLASH_PP, 0x00, 0x00});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_FLASH_PP, STATUS_CMD_OK,
                                       STATUS_CMD_OK}));
  CHECK(!cmdtest::hasHardwareActivity());
}

TEST_CASE(hvpp_read_eeprom_loads_command_once_and_caches_page) {
  Session s = preparedPp(true);
  driveDataBus(0x6C);
  CHECK(testutil::send(s, 0x90, {CMD_LOAD_ADDRESS, 0x00, 0x00, 0x00, 0xFE}).size() > 0);
  hosthal::clearEvents();

  // 4 bytes from 0x00FE through 0x0101: crosses the 0xFF -> 0x100 boundary.
  std::vector<uint8_t> out =
      testutil::send(s, 0x91, {CMD_READ_EEPROM_PP, 0x00, 0x04});
  CHECK(testutil::frameIsValid(out));
  std::vector<uint8_t> body = testutil::frameBody(out);
  CHECK_EQ((size_t)body.size(), (size_t)7);
  CHECK_EQ((int)body[0], (int)CMD_READ_EEPROM_PP);
  CHECK_EQ((int)body[1], (int)STATUS_CMD_OK);
  for (int i = 0; i < 4; i++) CHECK_EQ((int)body[2 + i], 0x6C);
  CHECK_EQ((int)body[6], (int)STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0x102);

  // One loadCommand(0x03) total; high address 0x00 once, reloaded to 0x01 at
  // 0x0100; low address per byte.
  std::vector<int> ops = xtalRises();
  CHECK_EQ((size_t)ops.size(), (size_t)7);
  if (ops.size() == 7) {
    CHECK(isCommand(decodeXtalOp(ops[0]), 0x03));
    CHECK(isAddress(decodeXtalOp(ops[1]), 0x00, true));
    CHECK(isAddress(decodeXtalOp(ops[2]), 0xFE, false));
    CHECK(isAddress(decodeXtalOp(ops[3]), 0xFF, false));
    CHECK(isAddress(decodeXtalOp(ops[4]), 0x01, true));
    CHECK(isAddress(decodeXtalOp(ops[5]), 0x00, false));
    CHECK(isAddress(decodeXtalOp(ops[6]), 0x01, false));
  }
  CHECK_EQ(countPinEdges(kLpOe, false), 4);

  // First page high address 0xFF is loaded (no 0xFF sentinel skip).
  s = preparedPp(true);
  driveDataBus(0x44);
  CHECK(testutil::send(s, 0x92, {CMD_LOAD_ADDRESS, 0x00, 0x00, 0xFF, 0x00}).size() > 0);
  hosthal::clearEvents();
  out = testutil::send(s, 0x93, {CMD_READ_EEPROM_PP, 0x00, 0x02});
  body = testutil::frameBody(out);
  CHECK_EQ((size_t)body.size(), (size_t)5);
  CHECK_EQ((int)body[1], (int)STATUS_CMD_OK);
  for (int i = 0; i < 2; i++) CHECK_EQ((int)body[2 + i], 0x44);
  CHECK_EQ((int)body[4], (int)STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0xFF02);
  ops = xtalRises();
  CHECK_EQ((size_t)ops.size(), (size_t)4);
  if (ops.size() == 4) {
    CHECK(isCommand(decodeXtalOp(ops[0]), 0x03));
    CHECK(isAddress(decodeXtalOp(ops[1]), 0xFF, true));
    CHECK(isAddress(decodeXtalOp(ops[2]), 0x00, false));
    CHECK(isAddress(decodeXtalOp(ops[3]), 0x01, false));
  }

  // Zero-size read stays a bus no-op.
  s = preparedPp(true);
  hosthal::clearEvents();
  out = testutil::send(s, 0x94, {CMD_READ_EEPROM_PP, 0x00, 0x00});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_EEPROM_PP, STATUS_CMD_OK,
                                       STATUS_CMD_OK}));
  CHECK(!cmdtest::hasHardwareActivity());
}
