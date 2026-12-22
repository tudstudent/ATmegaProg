/*
  test_hvsp_enter_leave.cpp
  Shield HVSP ENTER/LEAVE timing and pin-safety tests: VCC powerOffDelay
  low->delay->high, 100 us stabilization, synchCycles SCI pulses, HV apply
  and fault cleanup, resetDelayMs/resetDelayUs after HV, >=50 us wait before
  PEN2/SDO input release, ignored parameters, LEAVE safe idle, STK600 enter
  (0x3D) / leave (0x3E) aliases, and SDO input after setupHVxP.
*/

#include <vector>

#include "V2commands.h"
#include "config.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "targets/package_db.h"
#include "test_runner.h"
#include "commands_test_utils.h"
#include "hvsp_test_utils.h"

using namespace hvsptest;
using cmdtest::expectSimpleResponse;
using cmdtest::fresh;

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

TEST_CASE(hvsp_enter_timing_params_and_pins) {
  Session s = fresh();
  s.currentMCUpackage = kHvspPackage;
  frontendInit();
  hosthal::clearEvents();

  // stab=10, cmdexe=9, sync=6, latch=1, toggle=5 (nonzero=yes),
  // powerOff=2, rstMs=3, rstUs=4 (40 us).
  std::vector<uint8_t> out = testutil::send(
      s, 0x10, enterBody(10, 9, 6, 1, 5, 2, 3, 4));
  expectSimpleResponse(out, 0x10, CMD_ENTER_PROGMODE_HVSP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_HVSP);
  CHECK_EQ((int)s.STKP_stabDelay, 10);
  CHECK_EQ((int)s.STKP_cmdexeDelay, 9);
  CHECK_EQ((int)s.STKP_synchLoops, 6);
  CHECK_EQ((int)s.STKP_latchCycles, 1);
  CHECK_EQ((int)s.STKP_toggleVtg, 5);
  CHECK_EQ((int)s.STKP_powerOffDelay, 2);
  CHECK_EQ((int)s.STKP_resetDelayMs, 3);
  CHECK_EQ((int)s.STKP_resetDelayUs, 4);

  // Power-off delay: VCC low -> DelayMs(2) -> VCC high.
  const int powerOff = findDelayMs(2);
  CHECK(powerOff >= 1);
  if (powerOff >= 1) {
    const std::vector<hosthal::Event>& ev = hosthal::events();
    const hosthal::Event& before = ev[powerOff - 1];
    CHECK(before.type == hosthal::EventType::PortWrite);
    CHECK_EQ((int)before.a, (int)HAL_PORTF);
    CHECK_EQ((int)(before.b & 0x02), 0);
    CHECK((size_t)powerOff + 1 < ev.size());
    if ((size_t)powerOff + 1 < ev.size()) {
      const hosthal::Event& after = ev[powerOff + 1];
      CHECK(after.type == hosthal::EventType::PortWrite);
      CHECK_EQ((int)after.a, (int)HAL_PORTF);
      CHECK_EQ((int)(after.b & 0x02), 0x02);
    }
  }
  const int vccHigh = findPinEdge(kVccPin, true);
  CHECK(vccHigh > powerOff);
  const int stab100 = findDelayUs(100, (size_t)powerOff + 1);
  CHECK(stab100 > vccHigh);
  // stabDelay ms is applied after the always-kept 100 us stabilization and
  // before the synchronization pulses.
  const int stabMs = findDelayMs(10, (size_t)stab100 + 1);
  CHECK(stabMs > stab100);

  // synchCycles=6: six SCI high pulses, each high/low 10 us, before HV on.
  CHECK_EQ(countPinEdges(kSciPin, true), 6);
  const int firstSync = findPinEdge(kSciPin, true);
  int lastSync = firstSync;
  for (int i = 1; i < 6; i++) {
    lastSync = findPinEdge(kSciPin, true, (size_t)lastSync + 1);
    CHECK(lastSync >= 0);
  }
  CHECK(firstSync > stabMs);
  const int hvOn = findDigitalWrite(HVxP_ON_12V, HAL_LOW);
  CHECK(hvOn > lastSync);
  // No bogus delays from raw toggleVtg/latch cycles values.
  CHECK_EQ(findDelayMs(1), -1);
  CHECK_EQ(findDelayMs(5), -1);
  // powerOff(2) + stabDelay(10) + resetMs(3) + cmdexeDelay(9).
  CHECK_EQ(countDelayMs(), 4);
  // Header 10 us sync delays (6*2) + 10 us HV fault-check delay.
  CHECK_EQ(countDelayUs(10, (size_t)stab100 + 1), 13);

  // Reset delays after HV on: resetDelayMs(3), resetDelayUs*10 (40 us),
  // then 300 us wait (>= 50 us) before releasing PEN2/SDO to inputs.
  const int rstMs = findDelayMs(3, (size_t)hvOn + 1);
  const int rstUs = findDelayUs(40, (size_t)rstMs + 1);
  const int wait300 = findDelayUs(300, (size_t)rstUs + 1);
  CHECK(rstMs > hvOn);
  CHECK(rstUs > rstMs);
  CHECK(wait300 > rstUs);
  // PEN2 (logical 37 -> PORTA bit5) is released to input after wait300.
  const std::vector<hosthal::Event>& ev = hosthal::events();
  int pen2Release = -1;
  for (size_t i = (size_t)wait300 + 1; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DdrWrite &&
        ev[i].a == HAL_PORTA && (ev[i].b & 0x20) == 0) {
      pen2Release = (int)i;
      break;
    }
  }
  CHECK(pen2Release > wait300);
  // cmdexeDelay (9 ms) is honored after the post-HV wait/PEN2 release.
  const int cmdExe = findDelayMs(9, (size_t)pen2Release + 1);
  CHECK(cmdExe > pen2Release);

  // Final active pin modes: VCC high/output, GND low/output, RESET low/output,
  // SCI/SDI/SII outputs low, PEN0/PEN1 outputs low, PEN2/SDO inputs.
  CHECK(pinDdrBit(kVccPin));
  CHECK(pinLevelAt(-1, kVccPin));
  CHECK(pinDdrBit(kGndPin));
  CHECK(!pinLevelAt(-1, kGndPin));
  CHECK(pinDdrBit(kResetPin));
  CHECK(!pinLevelAt(-1, kResetPin));
  CHECK(pinDdrBit(kSciPin));
  CHECK(pinDdrBit(kSdiPin));
  CHECK(pinDdrBit(kSiiPin));
  CHECK(pinDdrBit(kPen0Pin));
  CHECK(pinDdrBit(kPen1Pin));
  CHECK(!pinDdrBit(kPen2Pin));
  CHECK(!pinDdrBit(kSdoPin));
  CHECK(!pinLevelAt(-1, kSdoPin));
}

TEST_CASE(hvsp_enter_zero_power_off_has_no_ms_delay) {
  Session s = fresh();
  s.currentMCUpackage = kHvspPackage;
  frontendInit();
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(
      s, 0x11, enterBody(0, 0, 0, 0, 0, 0, 0, 0));
  expectSimpleResponse(out, 0x11, CMD_ENTER_PROGMODE_HVSP, STATUS_CMD_OK);
  CHECK_EQ(countDelayMs(), 0);
  const int vccHigh = findPinEdge(kVccPin, true);
  CHECK(vccHigh >= 0);
  // toggleVtg == 0: VCC is powered on once from the setup low state with no
  // off->delay->on toggle sequence (only one rising edge).
  CHECK_EQ(countPinEdges(kVccPin, true), 1);
}

TEST_CASE(hvsp_enter_toggle_vtg_zero_does_not_cycle_vcc) {
  Session s = fresh();
  s.currentMCUpackage = kHvspPackage;
  frontendInit();
  hosthal::clearEvents();
  // toggle=0 with a nonzero powerOffDelay: no off pulse and no off delay.
  std::vector<uint8_t> out = testutil::send(
      s, 0x12, enterBody(0, 0, 0, 0, 0, 5, 0, 0));
  expectSimpleResponse(out, 0x12, CMD_ENTER_PROGMODE_HVSP, STATUS_CMD_OK);
  CHECK_EQ(findDelayMs(5), -1);
  CHECK_EQ(countPinEdges(kVccPin, true), 1);
  CHECK_EQ(countPinEdges(kVccPin, false), 0);  // setup low write isn't an edge from high
}

TEST_CASE(hvsp_leave_timing_fields_and_short_frames) {
  // AVR068 LEAVE_HVSP [cmd, stabDelay ms, resetDelay ms].
  Session s = fresh();
  enterHvsp(s);
  hosthal::clearEvents();
  uint64_t t0 = hosthal::nowUs();
  std::vector<uint8_t> out =
      testutil::send(s, 0x13, {CMD_LEAVE_PROGMODE_HVSP, 0x04, 0x06});
  uint64_t elapsed = hosthal::nowUs() - t0;
  expectSimpleResponse(out, 0x13, CMD_LEAVE_PROGMODE_HVSP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  const int pre = findDelayMs(4);
  const int post = findDelayMs(6);
  CHECK(pre >= 0);
  CHECK(post > pre);
  const int hvOff = findDigitalWrite(HVxP_ON_12V, HAL_HIGH);
  CHECK(hvOff > pre);
  CHECK(elapsed >= (uint64_t)10000);

  // Short frame (len 1): absent fields default 0, no delays.
  Session s2 = fresh();
  enterHvsp(s2);
  hosthal::clearEvents();
  out = testutil::send(s2, 0x14, {CMD_LEAVE_PROGMODE_HVSP});
  expectSimpleResponse(out, 0x14, CMD_LEAVE_PROGMODE_HVSP, STATUS_CMD_OK);
  CHECK_EQ(countDelayMs(), 0);
  // Len 2 with stabDelay 0: resetDelay absent -> no delay.
  Session s3 = fresh();
  enterHvsp(s3);
  hosthal::clearEvents();
  out = testutil::send(s3, 0x15, {CMD_LEAVE_PROGMODE_HVSP, 0});
  expectSimpleResponse(out, 0x15, CMD_LEAVE_PROGMODE_HVSP, STATUS_CMD_OK);
  CHECK_EQ(countDelayMs(), 0);
}

TEST_CASE(hvsp_enter_fault_path_cleans_up_safely) {
  Session s = fresh();
  s.currentMCUpackage = kHvspPackage;
  frontendInit();
  hosthal::setPinInput(VPP_CSENSE, true);
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0x12, enterBodyDefault());
  expectSimpleResponse(out, 0x12, CMD_ENTER_PROGMODE_HVSP, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_ENTER_PROGMODE_HVSP);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  const int hvOn = findDigitalWrite(HVxP_ON_12V, HAL_LOW);
  const int hvOff = findDigitalWrite(HVxP_ON_12V, HAL_HIGH, (size_t)hvOn + 1);
  CHECK(hvOn >= 0);
  CHECK(hvOff > hvOn);
  CHECK(allShieldPinsInput());
  CHECK_EQ((int)(hosthal::pinOut(HVxP_ON_12V)), HAL_HIGH);
}

TEST_CASE(hvsp_leave_safe_idle_and_stk600_aliases) {
  Session s = fresh();
  enterHvsp(s);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_HVSP);
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0x14, {CMD_LEAVE_PROGMODE_HVSP});
  expectSimpleResponse(out, 0x14, CMD_LEAVE_PROGMODE_HVSP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ(s.newClear, true);
  CHECK(findDigitalWrite(HVxP_ON_12V, HAL_HIGH) >= 0);
  CHECK(allShieldPinsInput());
  CHECK_EQ((int)hosthal::pinOut(HVxP_ON_12V), (int)HAL_HIGH);

  // STK600 aliases 0x3D/0x3E map to the same enter/leave handlers and echo
  // the request command byte.
  Session s2 = fresh();
  s2.currentMCUpackage = kHvspPackage;
  frontendInit();
  hosthal::clearEvents();
  std::vector<uint8_t> aliasEnter =
      enterBody(0, 0, 0, 0, 0, 0, 0, 0, CMD_ENTER_PROGMODE_HVSP_STK600);
  out = testutil::send(s2, 0x20, aliasEnter);
  expectSimpleResponse(out, 0x20, CMD_ENTER_PROGMODE_HVSP_STK600,
                       STATUS_CMD_OK);
  CHECK_EQ((int)s2.progMode, (int)STK_PROGMODE_HVSP);
  out = testutil::send(s2, 0x21, {CMD_LEAVE_PROGMODE_HVSP_STK600});
  expectSimpleResponse(out, 0x21, CMD_LEAVE_PROGMODE_HVSP_STK600,
                       STATUS_CMD_OK);
  CHECK_EQ((int)s2.progMode, (int)STK_PROGMODE_NONE);
  CHECK(allShieldPinsInput());

  // Repeated normal enter/leave cycle works.
  Session s3 = fresh();
  enterHvsp(s3, 0, 0x30);
  CHECK_EQ((int)s3.progMode, (int)STK_PROGMODE_HVSP);
  out = testutil::send(s3, 0x32, {CMD_LEAVE_PROGMODE_HVSP, 0x00});
  expectSimpleResponse(out, 0x32, CMD_LEAVE_PROGMODE_HVSP, STATUS_CMD_OK);
  enterHvsp(s3, 0, 0x34);
  CHECK_EQ((int)s3.progMode, (int)STK_PROGMODE_HVSP);
}

TEST_CASE(hvsp_setup_leaves_sdo_input_and_enter_keeps_pen2_until_release) {
  Session s = fresh();
  s.currentMCUpackage = kHvspPackage;
  CHECK_EQ((int)setupHVxP(s, kHvspPackage, true), 2);
  // HVSP profile: SDO (PORTA bit3) is the target's data output -> input.
  CHECK(!pinDdrBit(kSdoPin));
  CHECK_EQ((int)(hosthal::portReg(HAL_PORTA) & 0x08), 0);
  // PEN2/PEN1/PEN0, SII, SCI, SDI are outputs.
  CHECK(pinDdrBit(kPen2Pin));
  CHECK(pinDdrBit(kPen1Pin));
  CHECK(pinDdrBit(kPen0Pin));
  CHECK(pinDdrBit(kSiiPin));
  CHECK(pinDdrBit(kSciPin));
  CHECK(pinDdrBit(kSdiPin));

  // ENTER drives PEN2 low until the post-HV release, after which PEN2 and
  // SDO are inputs.
  frontendInit();
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0x40, enterBodyDefault());
  expectSimpleResponse(out, 0x40, CMD_ENTER_PROGMODE_HVSP, STATUS_CMD_OK);
  CHECK(!pinDdrBit(kPen2Pin));
  CHECK(!pinDdrBit(kSdoPin));
}

#else

// Bare direct-HVSP-header tests: fixed profile 12 (default) or 13, external
// target VCC, RESET via the D39/D40 reset-driver output (HVPP_Reset node).
TEST_CASE(hvsp_bare_enter_leave_profile_and_reset_driver) {
  Session s = fresh();
  frontendInit();
  hosthal::clearEvents();

  // ENTER with no package selected: bare auto-selects ATMEGAPROG_BARE_HVSP_PACKAGE.
  // syncCycles=6, stabDelay=10, cmdexeDelay=9, latch=1, toggle=5 (no
  // switch: VCC cannot be cycled), powerOffDelay=2 (no off pulse so skipped),
  // resetMs=3, resetUs=4 (40 us).
  std::vector<uint8_t> out =
      testutil::send(s, 0x10, enterBody(10, 9, 6, 1, 5, 2, 3, 4));
  expectSimpleResponse(out, 0x10, CMD_ENTER_PROGMODE_HVSP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_HVSP);
  CHECK_EQ((int)s.currentMCUpackage, (int)ATMEGAPROG_BARE_HVSP_PACKAGE);
  CHECK_EQ((int)s.STKError, 0);
  CHECK_EQ((int)s.STKP_synchLoops, 6);
  CHECK_EQ((int)s.STKP_powerOffDelay, 2);
  CHECK_EQ((int)s.STKP_resetDelayMs, 3);
  CHECK_EQ((int)s.STKP_resetDelayUs, 4);

  // External target VCC only: VCC/GND placeholders are unmapped no-ops and
  // the powerOffDelay is not applied as a VCC-off delay (bare drivesVcc=false).
  CHECK_EQ((int)frontendPinMask(kVccPin), 0);
  CHECK_EQ((int)frontendPinMask(kGndPin), 0);
  CHECK(!pinDdrBit(kVccPin));
  CHECK(!pinDdrBit(kGndPin));
  CHECK_EQ(findDelayMs(2), -1);  // no VCC off pulse -> powerOffDelay unused
  CHECK_EQ(findDelayMs(1), -1);
  CHECK_EQ(findDelayMs(5), -1);
  // stabDelay(10) + resetDelayMs(3) + cmdexeDelay(9) = 3 ms delays.
  CHECK_EQ(countDelayMs(), 3);
  CHECK(findDelayMs(10) >= 0);   // stabDelay
  CHECK(findDelayMs(3) >= 0);    // resetDelayMs
  const int cmdExe = findDelayMs(9);
  CHECK(cmdExe > findDelayUs(300));
  const int stabMs = findDelayMs(10);
  const int stab100 = findDelayUs(100);
  CHECK(stabMs > stab100);

  // Reset driver: D40 sink released -> 2 us dead time -> D39 12 V on, and
  // D39/D40 are never driven high together (HVPP/HVSP reset sequence).
  const std::vector<hosthal::Event>& ev = hosthal::events();
  const int hvOn = cmdtest::findPortWrite(HAL_PORTG, 0x06, 0x04);
  CHECK(hvOn >= 2);
  if (hvOn >= 2) {
    CHECK(ev[hvOn - 1].type == hosthal::EventType::DelayUs);
    CHECK_EQ((int)ev[hvOn - 1].a, 2);
    CHECK(ev[hvOn - 2].type == hosthal::EventType::PortWrite);
    CHECK_EQ((int)ev[hvOn - 2].a, (int)HAL_PORTG);
    CHECK_EQ((int)ev[hvOn - 2].b, 0x00);
  }
  for (const hosthal::Event& e : ev) {
    if (e.type == hosthal::EventType::PortWrite && e.a == HAL_PORTG) {
      CHECK((e.b & 0x06) != 0x06);
    }
  }
  CHECK_EQ(countPinEdges(kSciPin, true), 6);
  CHECK(findDelayUs(40) >= 0);
  CHECK(findDelayUs(40) > hvOn);
  CHECK(findDelayUs(300) > findDelayUs(40));

  // Final active pin state: reset driver D39=1/D40=0; SCI/SDI/SII and
  // profile-specific PEN pins are outputs low; pushed PEN2/SDO are released
  // to inputs; unused pins stay inputs low.
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), 0x04);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTG), 0x06);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTL), 0x00);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTK), 0x00);
  const int expectedDdrL = (ATMEGAPROG_BARE_HVSP_PACKAGE == 13) ? 0x3B : 0x38;
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTL), expectedDdrL);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTK), 0);
  CHECK(pinDdrBit(kSciPin));
  CHECK(pinDdrBit(kSdiPin));
  CHECK(pinDdrBit(kSiiPin));
  CHECK(!pinLevelAt(-1, kSciPin));
  CHECK(!pinLevelAt(-1, kSdiPin));
  CHECK(!pinLevelAt(-1, kSiiPin));
  CHECK(!pinDdrBit(kPen2Pin));  // released after HV entry
  CHECK(!pinDdrBit(kSdoPin));
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0);

  // LEAVE: 12 V off -> 2 us dead time -> sink on, all extended pins inputs
  // low, hardware reset driver remains in safe idle (D39=0, D40=1).
  hosthal::clearEvents();
  out = testutil::send(s, 0x11, {CMD_LEAVE_PROGMODE_HVSP});
  expectSimpleResponse(out, 0x11, CMD_LEAVE_PROGMODE_HVSP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ(s.newClear, true);
  const int hvOff = cmdtest::findPortWrite(HAL_PORTG, 0x06, 0x00);
  const int sinkOn = cmdtest::findPortWrite(HAL_PORTG, 0x06, 0x02,
                                            hvOff >= 0 ? (size_t)hvOff + 1 : 0);
  CHECK(hvOff >= 0);
  CHECK(sinkOn > hvOff);
  if (hvOff >= 0 && sinkOn > hvOff) {
    CHECK(hosthal::events()[hvOff + 1].type == hosthal::EventType::DelayUs);
    CHECK_EQ((int)hosthal::events()[hvOff + 1].a, 2);
  }
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), 0x02);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTG), 0x06);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTA), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTC), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTC), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTL), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTL), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTK), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTK), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB), 0);
}

TEST_CASE(hvsp_bare_then_hvpp_selects_generic_fixture_profile) {
  Session s = fresh();
  frontendInit();
  // Enter HVSP first (bare profile 12/13), leave, then enter HVPP. HVPP
  // uses the target-independent fixed-signal fixture (profile 10) and sets
  // currentMCUpackage to that profile (deterministic virtual card IDs, no
  // stale HVSP preset carryover).
  std::vector<uint8_t> out = testutil::send(s, 0x10, enterBodyDefault());
  expectSimpleResponse(out, 0x10, CMD_ENTER_PROGMODE_HVSP, STATUS_CMD_OK);
  CHECK_EQ((int)s.currentMCUpackage, (int)ATMEGAPROG_BARE_HVSP_PACKAGE);
  out = testutil::send(s, 0x11, {CMD_LEAVE_PROGMODE_HVSP});
  expectSimpleResponse(out, 0x11, CMD_LEAVE_PROGMODE_HVSP, STATUS_CMD_OK);

  hosthal::clearEvents();
  hosthal::driveExternal(HAL_PORTC, 0x80, 0x80);  // RDY/BSY high
  out = testutil::send(s, 0x12,
                       {CMD_ENTER_PROGMODE_PP, 0, 0, 6, 0, 0, 0, 0});
  expectSimpleResponse(out, 0x12, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_HVPP);
  CHECK_EQ((int)s.currentMCUpackage, (int)ATMEGAPROG_BARE_HVPP_PROFILE);
  CHECK_EQ((int)s.currentMCU.size, 40);
  CHECK_EQ((int)s.HVPP.PAGEL, 9);
  CHECK_EQ((int)s.HVPP.DATA[0], 1);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0xFF);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTL), 0);  // HVSP pins released to input
  CHECK_EQ((int)hosthal::portReg(HAL_PORTL), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTK), 0);
  // Virtual STK600 card IDs report the fixed fixture profile (RC 0x05 /
  // SC 0xF1), not profile 0xFF or the previous HVSP preset.
  out = testutil::send(s, 0x14, {CMD_GET_PARAMETER, PARAM_ROUTINGCARD_ID});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK,
                                       0x05}));
  out = testutil::send(s, 0x15, {CMD_GET_PARAMETER, PARAM_SOCKETCARD_ID});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK,
                                       0xF1}));
  out = testutil::send(s, 0x16, {CMD_LEAVE_PROGMODE_PP, 0, 0});
  expectSimpleResponse(out, 0x16, CMD_LEAVE_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), 0x02);
}

TEST_CASE(hvsp_bare_leave_optional_delays) {
  Session s = fresh();
  enterHvsp(s);
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0x20, {CMD_LEAVE_PROGMODE_HVSP, 0x04, 0x06});
  expectSimpleResponse(out, 0x20, CMD_LEAVE_PROGMODE_HVSP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  const int pre = findDelayMs(4);
  const int post = findDelayMs(6);
  CHECK(pre >= 0);
  CHECK(post > pre);
  const int hvOff = cmdtest::findPortWrite(HAL_PORTG, 0x06, 0x00);
  CHECK(hvOff > pre);
  // Short frame: no delays.
  Session s2 = fresh();
  enterHvsp(s2);
  hosthal::clearEvents();
  out = testutil::send(s2, 0x21, {CMD_LEAVE_PROGMODE_HVSP});
  expectSimpleResponse(out, 0x21, CMD_LEAVE_PROGMODE_HVSP, STATUS_CMD_OK);
  CHECK_EQ(countDelayMs(), 0);
}

#endif  // ATMEGAPROG_FRONTEND_SHIELD
