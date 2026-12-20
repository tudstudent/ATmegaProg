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

  // stab=10, cmdexe=9, sync=6, latch=1, toggle=5, powerOff=2, rstMs=3,
  // rstUs=4 (40 us). stab/cmdexe/latch/toggle are parsed/stored only.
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

  // synchCycles=6: six SCI high pulses, each high/low 10 us, before HV on.
  CHECK_EQ(countPinEdges(kSciPin, true), 6);
  const int firstSync = findPinEdge(kSciPin, true);
  int lastSync = firstSync;
  for (int i = 1; i < 6; i++) {
    lastSync = findPinEdge(kSciPin, true, (size_t)lastSync + 1);
    CHECK(lastSync >= 0);
  }
  CHECK(firstSync > stab100);
  const int hvOn = findDigitalWrite(HVxP_ON_12V, HAL_LOW);
  CHECK(hvOn > lastSync);
  // Ignored params produce no ms delays: only powerOff(2) + resetMs(3).
  CHECK_EQ(findDelayMs(10), -1);
  CHECK_EQ(findDelayMs(9), -1);
  CHECK_EQ(findDelayMs(1), -1);
  CHECK_EQ(findDelayMs(5), -1);
  CHECK_EQ(countDelayMs(), 2);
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
  // Explicit VCC low write occurs before the high edge.
  int vccLowBefore = -1;
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (int i = 0; i < vccHigh && i < (int)ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::PortWrite &&
        ev[i].a == HAL_PORTF && (ev[i].b & 0x02) == 0) {
      vccLowBefore = i;
    }
  }
  CHECK(vccLowBefore >= 0);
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

#endif  // SHIELD
