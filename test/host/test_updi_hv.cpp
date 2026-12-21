/*
  test_updi_hv.cpp
  UPDI 12 V HV activation tests (both frontends):
    - XPRG_PARAM_12V_UPDI_ACTIVATION one-shot flag validation and clearing
    - XPRG_PARAM_UPDI_HV_PULSE_US (0x1E, 100..1000 us, default 500)
    - ENTER pulse sequence on the shield built-in 12 V switch/4053 route to
      logical pin 4 (XPROG_PIN_RESET) and on the bare D39/D40 reset driver
      (sink off, 2 us dead time, 12 V on for pulse width, 12 V off, output
      high-Z), followed by normal UPDI BREAK/link init on DATA
    - one-shot consumption (second ENTER without re-arming has no pulse)
    - shield VPP_CSENSE fault abort/cleanup
    - HV release on LEAVE (shield 12 V off; bare D39/D40 both off/high-Z)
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
#include "xprog_test_utils.h"
#include "updi_test_utils.h"

using namespace xprogtest;
using namespace upditest;
using cmdtest::fresh;

namespace {

bool everPinOutput(uint8_t logicalPin) {
  if (!pinMapped(logicalPin)) return false;
  const uint8_t port = adapterPort(logicalPin);
  const uint8_t mask = adapterMask(logicalPin);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = 0; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DdrWrite && ev[i].a == port &&
        (ev[i].b & mask) != 0) {
      return true;
    }
  }
  return false;
}

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
int findDigitalWrite(int pin, uint8_t level, size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DigitalWrite &&
        (int)ev[i].a == pin && (uint8_t)ev[i].b == level) {
      return (int)i;
    }
  }
  return -1;
}

uint8_t digitalLevelBefore(int pin, int beforeIndex) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  uint8_t level = 0;
  const int limit = beforeIndex < 0 ? (int)ev.size() : beforeIndex;
  for (int i = 0; i < limit && i < (int)ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DigitalWrite &&
        (int)ev[i].a == pin) {
      level = (uint8_t)ev[i].b;
    }
  }
  return level;
}
#else
const uint8_t kBg1 = (uint8_t)(1u << BARE_BIT_PG1);  // D40 reset-low sink
const uint8_t kBg2 = (uint8_t)(1u << BARE_BIT_PG2);  // D39 12 V high-side

// Find a PORTG write where the masked bit equals setLevel (checking only the
// selected bit; other bits may change in the same write).
int findPortGBit(uint8_t bitMask, bool setLevel, size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::PortWrite &&
        ev[i].a == HAL_PORTG &&
        (((ev[i].b & bitMask) != 0) == setLevel)) {
      return (int)i;
    }
  }
  return -1;
}

bool everPortGOverlap() {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  uint8_t level = 0;
  for (size_t i = 0; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::PortWrite &&
        ev[i].a == HAL_PORTG) {
      level = (uint8_t)ev[i].b;
      if ((level & kBg1) != 0 && (level & kBg2) != 0) return true;
    }
  }
  return false;
}
#endif

int findFirstDataActivityAfter(int afterIndex) {
  const uint8_t dataPort = adapterPort(XPROG_PIN_DATA);
  const uint8_t dataMask = adapterMask(XPROG_PIN_DATA);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = (size_t)(afterIndex + 1); i < ev.size(); i++) {
    if ((ev[i].type == hosthal::EventType::PortWrite ||
         ev[i].type == hosthal::EventType::DdrWrite) &&
        ev[i].a == dataPort && (ev[i].b & dataMask) != 0) {
      return (int)i;
    }
  }
  return -1;
}

int findDelayUs(uint32_t us, size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayUs && ev[i].a == us) {
      return (int)i;
    }
  }
  return -1;
}

std::vector<uint8_t> leaveCmd() {
  return {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE};
}

void armHv(Session& s, uint8_t seq) {
  std::vector<uint8_t> out = testutil::send(
      s, seq, param8Body(XPRG_PARAM_12V_UPDI_ACTIVATION, 1));
  expectXprog(out, seq, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
}

void setPulseUs(Session& s, uint8_t seq, uint16_t us) {
  std::vector<uint8_t> out =
      testutil::send(s, seq, param16Body(XPRG_PARAM_UPDI_HV_PULSE_US, us));
  expectXprog(out, seq, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
}

}  // namespace

TEST_CASE(updi_hv_params_validation_defaults_and_no_activity) {
  Session s = fresh();
  CHECK_EQ((int)s.xprogUpdiHvPulseUs, 500);
  CHECK((s.xprogUpdiFlags & (XPROG_UPDI_FLAG_12V_ACTIVATION |
                             XPROG_UPDI_FLAG_12V_USED)) == 0);
  setModeUpdi(s, 0x10);
  hosthal::clearEvents();

  // 12 V activation flag: 1 arms, 0 clears, 2 rejected, wrong lengths FAILED.
  std::vector<uint8_t> out = testutil::send(
      s, 0x11, param8Body(XPRG_PARAM_12V_UPDI_ACTIVATION, 1));
  expectXprog(out, 0x11, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK((s.xprogUpdiFlags & XPROG_UPDI_FLAG_12V_ACTIVATION) != 0);
  out = testutil::send(
      s, 0x12, param8Body(XPRG_PARAM_12V_UPDI_ACTIVATION, 0));
  expectXprog(out, 0x12, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK((s.xprogUpdiFlags & XPROG_UPDI_FLAG_12V_ACTIVATION) == 0);
  out = testutil::send(
      s, 0x13, param8Body(XPRG_PARAM_12V_UPDI_ACTIVATION, 2));
  expectXprog(out, 0x13, XPRG_CMD_SET_PARAM, XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(s, 0x14,
                       {CMD_XPROG, XPRG_CMD_SET_PARAM,
                        XPRG_PARAM_12V_UPDI_ACTIVATION});
  expectXprog(out, 0x14, XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
  out = testutil::send(s, 0x15,
                       {CMD_XPROG, XPRG_CMD_SET_PARAM,
                        XPRG_PARAM_12V_UPDI_ACTIVATION, 0x01, 0x00});
  expectXprog(out, 0x15, XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);

  // Pulse width: 2-byte BE, exact length 5, range 100..1000 us.
  out = testutil::send(s, 0x20,
                       {CMD_XPROG, XPRG_CMD_SET_PARAM,
                        XPRG_PARAM_UPDI_HV_PULSE_US, 0x01});
  expectXprog(out, 0x20, XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
  out = testutil::send(s, 0x21,
                       {CMD_XPROG, XPRG_CMD_SET_PARAM,
                        XPRG_PARAM_UPDI_HV_PULSE_US, 0x01, 0xF4, 0x00});
  expectXprog(out, 0x21, XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
  const uint16_t bad[] = {0, 99, 1001, 65535};
  uint8_t seq = 0x22;
  for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
    out = testutil::send(
        s, seq++, param16Body(XPRG_PARAM_UPDI_HV_PULSE_US, bad[i]));
    expectXprog(out, seq - 1, XPRG_CMD_SET_PARAM, XPRG_ERR_ILLEGAL_PARAM);
    CHECK_EQ((int)s.xprogUpdiHvPulseUs, 500);
  }
  const uint16_t good[] = {100, 500, 1000};
  for (size_t i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
    out = testutil::send(
        s, seq++, param16Body(XPRG_PARAM_UPDI_HV_PULSE_US, good[i]));
    expectXprog(out, seq - 1, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    CHECK_EQ((int)s.xprogUpdiHvPulseUs, (int)good[i]);
  }
  CHECK(!cmdtest::hasHardwareActivity());
}

TEST_CASE(updi_hv_enter_pulses_once_then_normal_updi_session) {
  Session s = fresh();
  FakeUpdiTarget target;
  setModeUpdi(s, 0x10);
  setPulseUs(s, 0x11, 500);
  armHv(s, 0x12);
  target.setSibVersion('3');
  target.attach();
  hosthal::clearEvents();

  std::vector<uint8_t> out =
      testutil::send(s, 0x13, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, 0x13, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
  CHECK((s.xprogUpdiFlags & XPROG_UPDI_FLAG_12V_ACTIVATION) == 0);
  // The one-shot pulse was applied; normal UPDI communication followed.
  CHECK(target.keyMatched());
  CHECK(target.nvmp());
  CHECK(!target.vccEverDriven());
  CHECK(!everPinOutput(XPROG_PIN_VCC));
  CHECK(!pinDdrBit(XPROG_PIN_VCC));
  const std::vector<hosthal::Event>& ev = hosthal::events();

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  // 4053 routed to logical pin 4 (SELA=HIGH, SELB=LOW, SELC=HIGH) and the
  // 12 V switch (D9 active low) pulsed for 500 us.
  const int hvOn = findDigitalWrite(HVxP_ON_12V, HAL_LOW);
  CHECK(hvOn >= 0);
  const int hvOff = findDigitalWrite(HVxP_ON_12V, HAL_HIGH,
                                     hvOn >= 0 ? (size_t)hvOn + 1 : 0);
  CHECK(hvOff > hvOn);
  if (hvOn >= 0 && hvOff > hvOn) {
    CHECK_EQ((int)digitalLevelBefore(SELA, hvOn), (int)HAL_HIGH);
    CHECK_EQ((int)digitalLevelBefore(SELB, hvOn), (int)HAL_LOW);
    CHECK_EQ((int)digitalLevelBefore(SELC, hvOn), (int)HAL_HIGH);
    CHECK_EQ((int)(ev[hvOff].time_us - ev[hvOn].time_us), 500);
    CHECK(findDelayUs(10, (size_t)hvOn) > hvOn);
    CHECK(findDelayUs(490, (size_t)hvOn) > hvOn);
    const int firstData = findFirstDataActivityAfter(hvOff);
    CHECK(firstData > hvOff);
  }
  CHECK(!everPinOutput(XPROG_PIN_RESET));
  CHECK_EQ((int)hosthal::pinOut(HVxP_ON_12V), (int)HAL_HIGH);
#else
  // Bare reuses the D39/D40 reset driver: sink off, dead time, 12 V on for
  // 500 us, 12 V off, both off/high-Z; no overlap.
  const int hvOn = findPortGBit(kBg2, true);
  CHECK(hvOn >= 0);
  const int hvOff = findPortGBit(kBg2, false,
                                 hvOn >= 0 ? (size_t)hvOn + 1 : 0);
  CHECK(hvOff > hvOn);
  if (hvOn >= 0 && hvOff > hvOn) {
    CHECK_EQ((int)(ev[hvOn].b & kBg1), 0);  // sink off while 12 V is on
    CHECK_EQ((int)(ev[hvOff].b & kBg1), 0); // sink stays off (high-Z)
    CHECK_EQ((int)(ev[hvOff].time_us - ev[hvOn].time_us), 500);
    CHECK(findDelayUs(500, (size_t)hvOn) > hvOn);
    const int firstData = findFirstDataActivityAfter(hvOff);
    CHECK(firstData > hvOff);
  }
  CHECK(!everPortGOverlap());
#endif
  // Normal UPDI LEAVE releases the HV path and clears flags.
  out = testutil::send(s, 0x14, leaveCmd());
  expectXprog(out, 0x14, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK((s.xprogUpdiFlags & XPROG_UPDI_FLAG_12V_USED) == 0);
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  CHECK_EQ((int)hosthal::pinOut(HVxP_ON_12V), (int)HAL_HIGH);
#else
  CHECK_EQ((int)(hosthal::portReg(HAL_PORTG) & (kBg1 | kBg2)), 0);
  CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTG) & (kBg1 | kBg2)), (int)(kBg1 | kBg2));
#endif

  // One-shot: a second ENTER without re-arming performs no HV pulse.
  hosthal::clearEvents();
  out = testutil::send(s, 0x15, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, 0x15, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  CHECK_EQ(findDigitalWrite(HVxP_ON_12V, HAL_LOW), -1);
#else
  CHECK_EQ(findPortGBit(kBg2, true), -1);
#endif
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
  out = testutil::send(s, 0x16, leaveCmd());
  expectXprog(out, 0x16, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
}

TEST_CASE(updi_hv_pulse_width_parameter_reaches_frontend) {
  Session s = fresh();
  FakeUpdiTarget target;
  setModeUpdi(s, 0x20);
  setPulseUs(s, 0x21, 1000);
  armHv(s, 0x22);
  target.setSibVersion('3');
  target.attach();
  hosthal::clearEvents();

  std::vector<uint8_t> out =
      testutil::send(s, 0x23, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, 0x23, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  const std::vector<hosthal::Event>& ev = hosthal::events();
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  const int hvOn = findDigitalWrite(HVxP_ON_12V, HAL_LOW);
  const int hvOff = findDigitalWrite(HVxP_ON_12V, HAL_HIGH,
                                     hvOn >= 0 ? (size_t)hvOn + 1 : 0);
  CHECK(hvOn >= 0 && hvOff > hvOn);
  if (hvOn >= 0 && hvOff > hvOn) {
    CHECK_EQ((int)(ev[hvOff].time_us - ev[hvOn].time_us), 1000);
    CHECK(findDelayUs(990, (size_t)hvOn) > hvOn);
  }
#else
  const int hvOn = findPortGBit(kBg2, true);
  const int hvOff = findPortGBit(kBg2, false,
                                 hvOn >= 0 ? (size_t)hvOn + 1 : 0);
  CHECK(hvOn >= 0 && hvOff > hvOn);
  if (hvOn >= 0 && hvOff > hvOn) {
    CHECK_EQ((int)(ev[hvOff].time_us - ev[hvOn].time_us), 1000);
    CHECK(findDelayUs(1000, (size_t)hvOn) > hvOn);
  }
#endif
  out = testutil::send(s, 0x24, leaveCmd());
  expectXprog(out, 0x24, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
}

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
TEST_CASE(updi_hv_shield_fault_sense_aborts_and_cleans_up) {
  Session s = fresh();
  FakeUpdiTarget target;
  setModeUpdi(s, 0x30);
  setPulseUs(s, 0x31, 500);
  armHv(s, 0x32);
  target.setSibVersion('3');
  target.attach();
  hosthal::setPinInput(VPP_CSENSE, true);  // D2 high = 12 V fault
  hosthal::clearEvents();

  std::vector<uint8_t> out =
      testutil::send(s, 0x33, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, 0x33, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_FAILED);
  hosthal::setPinInput(VPP_CSENSE, false);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK((s.xprogUpdiFlags & (XPROG_UPDI_FLAG_12V_ACTIVATION |
                             XPROG_UPDI_FLAG_12V_USED)) == 0);
  // HV turned off, no UPDI BREAK/bytes sent, pins released safely.
  const int hvOn = findDigitalWrite(HVxP_ON_12V, HAL_LOW);
  const int hvOff = findDigitalWrite(HVxP_ON_12V, HAL_HIGH,
                                     hvOn >= 0 ? (size_t)hvOn + 1 : 0);
  CHECK(hvOn >= 0);
  CHECK(hvOff > hvOn);
  CHECK_EQ((int)hosthal::pinOut(HVxP_ON_12V), (int)HAL_HIGH);
  CHECK_EQ((int)target.receivedBytes().size(), 0);
  CHECK(!everPinOutput(XPROG_PIN_VCC));
  CHECK(!pinDdrBit(XPROG_PIN_VCC));
  CHECK(!pinDdrBit(XPROG_PIN_RESET));
  CHECK(!pinDdrBit(XPROG_PIN_CLK));
  CHECK(!pinDdrBit(XPROG_PIN_DATA));
}
#else
TEST_CASE(updi_hv_bare_fault_sense_capability_is_false_and_pulse_ok) {
  // Bare has no VPP_CSENSE divider: frontendHvFault() is always false and
  // the D39/D40 pulse path cannot fault-abort.
  hosthal::reset();
  CHECK(!frontendHvFault());
  hosthal::clearEvents();
  CHECK(frontendUpdiHvPulse(500));
  const int hvOn = findPortGBit(kBg2, true);
  const int hvOff = findPortGBit(kBg2, false,
                                 hvOn >= 0 ? (size_t)hvOn + 1 : 0);
  CHECK(hvOn >= 0 && hvOff > hvOn);
  CHECK(!everPortGOverlap());
  CHECK_EQ((int)(hosthal::portReg(HAL_PORTG) & (kBg1 | kBg2)), 0);
}
#endif
