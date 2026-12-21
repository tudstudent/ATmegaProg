/*
  test_frontend_bare_vcc.cpp
  Host tests for the optional bare D3/PE5 external target-VCC load-switch
  circuit (compiled only with -DATMEGAPROG_BARE_VCC_SWITCH=1): capability
  reporting, init default-on, frontendVccSwitch() pin control, logical VCC
  placeholder remains a no-op for TPI/PDI/UPDI/JTAG safety, and HVPP/HVSP
  ENTER toggleVtg power-cycle sequencing with powerOffDelay/progModeDelay.
*/

#include "config.h"

#if (ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560) && \
    (ATMEGAPROG_BARE_VCC_SWITCH != 0)

#include <vector>

#include "V2commands.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "test_runner.h"
#include "commands_test_utils.h"

using cmdtest::expectSimpleResponse;
using cmdtest::fresh;

namespace {

const uint8_t kPe5Mask = (uint8_t)(1u << BARE_BIT_PE5);

int findDelayMs(uint32_t ms) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = 0; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayMs && ev[i].a == ms) return (int)i;
  }
  return -1;
}

int findPe5Write(bool level, size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::PortWrite &&
        ev[i].a == HAL_PORTE &&
        (((ev[i].b & kPe5Mask) != 0) == level)) {
      return (int)i;
    }
  }
  return -1;
}

int countDelayMs(uint32_t ms) {
  int n = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::DelayMs && e.a == ms) n++;
  }
  return n;
}

}  // namespace

TEST_CASE(bare_vcc_switch_capability_init_and_control) {
  hosthal::reset();
  frontendInit();
  CHECK_EQ(g_frontendCaps.drivesVcc, false);
  CHECK_EQ(g_frontendCaps.hasVccSwitch, true);
  // Optional switch defaults ON after init (transparent target power).
  CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTE) & kPe5Mask), (int)kPe5Mask);
  CHECK_EQ((int)(hosthal::portReg(HAL_PORTE) & kPe5Mask), (int)kPe5Mask);
  // Logical VCC placeholder stays unmapped/no-op for TPI/PDI/UPDI/JTAG.
  uint8_t port = 0, mask = 0;
  CHECK(!frontendLogicalPin(19, port, mask));
  CHECK_EQ((int)frontendPinMask(19), 0);

  frontendVccSwitch(false);
  CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTE) & kPe5Mask), (int)kPe5Mask);
  CHECK_EQ((int)(hosthal::portReg(HAL_PORTE) & kPe5Mask), 0);
  frontendVccSwitch(true);
  CHECK_EQ((int)(hosthal::portReg(HAL_PORTE) & kPe5Mask), (int)kPe5Mask);
  // Disconnect preserves target-power state like permanent external VCC.
  frontendDisconnect();
  CHECK_EQ((int)(hosthal::portReg(HAL_PORTE) & kPe5Mask), (int)kPe5Mask);
}

TEST_CASE(bare_vcc_switch_hvpp_toggle_vtg_and_prog_mode_delay) {
  Session s = fresh();
  frontendInit();
  hosthal::clearEvents();
  hosthal::driveExternal(HAL_PORTC, 0x80, 0x80);  // RDY high
  // stab=1, progModeDelay=2, latch=6, toggleVtg=1, powerOff=3.
  std::vector<uint8_t> out = testutil::send(
      s, 0x10, {CMD_ENTER_PROGMODE_PP, 1, 2, 6, 1, 3, 0, 0});
  expectSimpleResponse(out, 0x10, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_HVPP);
  const int off = findPe5Write(false);
  const int d3 = findDelayMs(3);
  const int on = findPe5Write(true, off >= 0 ? (size_t)off + 1 : 0);
  CHECK(off >= 0);
  CHECK(d3 > off);
  CHECK(on > d3);
  const int d2 = findDelayMs(2);
  const int wrOe = cmdtest::findPortWrite(HAL_PORTC, 0x60, 0x60);
  CHECK(d2 > wrOe);  // progModeDelay after entry completes

  // toggleVtg == 0: no switch off pulse and powerOffDelay ignored.
  Session s2 = fresh();
  frontendInit();
  hosthal::clearEvents();
  hosthal::driveExternal(HAL_PORTC, 0x80, 0x80);
  out = testutil::send(
      s2, 0x11, {CMD_ENTER_PROGMODE_PP, 0, 0, 6, 0, 3, 0, 0});
  expectSimpleResponse(out, 0x11, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ(findPe5Write(false), -1);
  CHECK_EQ(findDelayMs(3), -1);
  CHECK_EQ(countDelayMs(3), 0);
}

TEST_CASE(bare_vcc_switch_hvsp_toggle_vtg_cycles_switch) {
  Session s = fresh();
  frontendInit();
  hosthal::clearEvents();
  // stab=0, cmdexe=0, sync=2, latch=1, toggle=1, powerOff=4, reset=0, us=0.
  std::vector<uint8_t> out = testutil::send(
      s, 0x20, {CMD_ENTER_PROGMODE_HVSP, 0, 0, 2, 1, 1, 4, 0, 0});
  expectSimpleResponse(out, 0x20, CMD_ENTER_PROGMODE_HVSP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_HVSP);
  const int off = findPe5Write(false);
  const int d4 = findDelayMs(4);
  const int on = findPe5Write(true, off >= 0 ? (size_t)off + 1 : 0);
  CHECK(off >= 0);
  CHECK(d4 > off);
  CHECK(on > d4);

  // toggle=0 leaves switch on (only init on, handler no off pulse).
  Session s2 = fresh();
  frontendInit();
  hosthal::clearEvents();
  out = testutil::send(
      s2, 0x21, {CMD_ENTER_PROGMODE_HVSP, 0, 0, 0, 1, 0, 4, 0, 0});
  expectSimpleResponse(out, 0x21, CMD_ENTER_PROGMODE_HVSP, STATUS_CMD_OK);
  CHECK_EQ(findPe5Write(false), -1);
  CHECK_EQ(findDelayMs(4), -1);
}

#endif
