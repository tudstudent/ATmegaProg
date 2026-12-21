/*
  test_osccal_jtag.cpp
  AVR053 CMD_OSCCAL calibration on the classic AVR JTAG path (both frontends):
  active classic JTAG session -> clean TAP leave, C-clock on TDI, TDO pull-up
  + 8-transition handshake, timeout / TDO-low failure, pin/clock cleanup, and
  clean rejection of unsupported active modes (XMEGA JTAG, PDI/TPI/UPDI/etc.)
  without pin activity. AVR053 2.6: MOSI/MISO on ISP or TDI/TDO on JTAG.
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
#include "jtag_test_utils.h"
#include "fake_jtag_tap.h"

using cmdtest::fresh;
using cmdtest::hasHardwareActivity;

namespace {

struct CalObserver {
  uint8_t port;
  uint8_t mask;
  int mode;  // 0 = success toggle pattern, 1 = held high/timeout, 2 = low/fail
  int reads;
};

void calReadObserver(void* ctx, uint8_t port) {
  CalObserver* o = static_cast<CalObserver*>(ctx);
  if (port != o->port) return;
  if (!hosthal::calClockActive()) return;
  bool level = false;
  if (o->mode == 0) {
    level = (o->reads % 2) == 0;  // baseline 1, then 0/1/0/1/0/1/0/1
  } else if (o->mode == 1) {
    level = true;
  } else {
    level = false;
  }
  o->reads++;
  hosthal::driveExternal(o->port, o->mask, level ? o->mask : 0);
}

void enterClassicJtag(Session& s, FakeClassicJtagTarget& target,
                      uint8_t seq = 0x10) {
  target.attach();
  jtagtest::setModeJtag(s, seq);
  jtagtest::setVariant(s, (uint8_t)(seq + 1), XPRG_JTAG_VARIANT_CLASSIC);
  std::vector<uint8_t> out = testutil::send(
      s, (uint8_t)(seq + 2), {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, (uint8_t)(seq + 2), XPRG_CMD_ENTER_PROGMODE,
                         XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_JTAG);
  CHECK_EQ((int)s.jtagActiveVariant, (int)XPRG_JTAG_VARIANT_CLASSIC);
}

bool ddrBit(uint8_t logicalPin) {
  uint8_t port = 0, mask = 0;
  if (!frontendLogicalPin(logicalPin, port, mask)) return false;
  return (hosthal::ddrReg(port) & mask) != 0;
}

}  // namespace

TEST_CASE(osccal_jtag_classic_success_tdi_clock_tdo_handshake_cleanup) {
  Session s = fresh();
  FakeClassicJtagTarget target;
  enterClassicJtag(s, target, 0x10);
  CHECK(target.progEnabled());
  CHECK_EQ(s.jtagIdcode, (uint32_t)((0x9702u << 12) | (0x01Fu << 1) | 1u));

  uint8_t tdiPort = 0, tdiMask = 0, tdoPort = 0, tdoMask = 0;
  CHECK(frontendLogicalPin(JTAG_PIN_TDI, tdiPort, tdiMask));
  CHECK(frontendLogicalPin(JTAG_PIN_TDO, tdoPort, tdoMask));
  CalObserver obs = {tdoPort, tdoMask, 0, 0};
  hosthal::setPinReadObserver(&calReadObserver, &obs);

  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(s, 0x20, {CMD_OSCCAL});
  cmdtest::expectSimpleResponse(out, 0x20, CMD_OSCCAL, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ((int)s.jtagActiveVariant, 0);
  CHECK_EQ((int)s.STKError, 0);
  // Clean JTAG leave: programming enable cleared, AVR_RESET released, and
  // the 8 MISO/TDO transitions were sampled at 5 us (8 delays = 40 us).
  CHECK(!target.progEnabled());
  CHECK_EQ(hosthal::calClockStartCount(), 1);
  CHECK_EQ(hosthal::calClockStopCount(), 1);
  CHECK(!hosthal::calClockActive());
  CHECK_EQ((int)hosthal::calClockPort(), (int)tdiPort);
  CHECK_EQ((int)hosthal::calClockMask(), (int)tdiMask);
  CHECK_EQ(xprogtest::countUs(5), 8);
  // All JTAG pins released to safe inputs afterwards (GND may stay low
  // output, VCC is never driven).
  CHECK(!ddrBit(JTAG_PIN_TCK));
  CHECK(!ddrBit(JTAG_PIN_TMS));
  CHECK(!ddrBit(JTAG_PIN_TDI));
  CHECK(!ddrBit(JTAG_PIN_TDO));
  hosthal::setPinReadObserver(nullptr, nullptr);
}

TEST_CASE(osccal_jtag_timeout_tdo_low_failure_and_cleanup) {
  for (int mode = 1; mode <= 2; mode++) {
    Session s = fresh();
    FakeClassicJtagTarget target;
    enterClassicJtag(s, target, 0x30);
    uint8_t tdoPort = 0, tdoMask = 0;
    CHECK(frontendLogicalPin(JTAG_PIN_TDO, tdoPort, tdoMask));
    CalObserver obs = {tdoPort, tdoMask, mode, 0};
    hosthal::setPinReadObserver(&calReadObserver, &obs);
    hosthal::clearEvents();
    std::vector<uint8_t> out = testutil::send(s, 0x40, {CMD_OSCCAL});
    cmdtest::expectSimpleResponse(out, 0x40, CMD_OSCCAL, STATUS_CMD_FAILED);
    CHECK_EQ((int)s.STKError, CMD_OSCCAL);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
    CHECK_EQ((int)s.jtagActiveVariant, 0);
    CHECK(!target.progEnabled());
    CHECK_EQ(hosthal::calClockStartCount(), 1);
    CHECK_EQ(hosthal::calClockStopCount(), 1);
    CHECK(!hosthal::calClockActive());
    if (mode == 1) {
      // 32 ms bounded timeout at 5 us gap; halMillis() 1 ms granularity
      // after the JTAG leave delays gives 6246..6400 samples.
      CHECK(xprogtest::countUs(5) >= 6240);
      CHECK(xprogtest::countUs(5) <= 6400);
    } else {
      CHECK_EQ(xprogtest::countUs(5), 32);    // 32 low samples = failure
    }
    CHECK(!ddrBit(JTAG_PIN_TCK));
    CHECK(!ddrBit(JTAG_PIN_TMS));
    CHECK(!ddrBit(JTAG_PIN_TDI));
    CHECK(!ddrBit(JTAG_PIN_TDO));
    hosthal::setPinReadObserver(nullptr, nullptr);
  }
}

TEST_CASE(osccal_jtag_rejects_xmega_and_other_modes_cleanly) {
  // Active XMEGA JTAG has no AVR053 calibration interface: reject without
  // activity and keep the session untouched.
  {
    Session s = fresh();
    s.progMode = STK_PROGMODE_JTAG;
    s.jtagActiveVariant = XPRG_JTAG_VARIANT_XMEGA;
    hosthal::clearEvents();
    std::vector<uint8_t> out = testutil::send(s, 0x50, {CMD_OSCCAL});
    cmdtest::expectSimpleResponse(out, 0x50, CMD_OSCCAL, STATUS_CMD_FAILED);
    CHECK_EQ((int)s.STKError, CMD_OSCCAL);
    CHECK(!hasHardwareActivity());
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_JTAG);
    CHECK_EQ((int)s.jtagActiveVariant, (int)XPRG_JTAG_VARIANT_XMEGA);
  }
  // Other active modes and malformed frames reject with no pin activity.
  const uint8_t modes[] = {STK_PROGMODE_HVPP, STK_PROGMODE_HVSP,
                           STK_PROGMODE_TPI, STK_PROGMODE_PDI,
                           STK_PROGMODE_UPDI, STK_PROGMODE_DEBUGWIRE};
  for (uint8_t mode : modes) {
    Session s = fresh();
    s.progMode = mode;
    hosthal::clearEvents();
    std::vector<uint8_t> out = testutil::send(s, 0x51, {CMD_OSCCAL});
    cmdtest::expectSimpleResponse(out, 0x51, CMD_OSCCAL, STATUS_CMD_FAILED);
    CHECK_EQ((int)s.STKError, CMD_OSCCAL);
    CHECK(!hasHardwareActivity());
    CHECK_EQ((int)s.progMode, (int)mode);
  }
  {
    Session s = fresh();
    s.progMode = STK_PROGMODE_JTAG;
    s.jtagActiveVariant = XPRG_JTAG_VARIANT_CLASSIC;
    hosthal::clearEvents();
    std::vector<uint8_t> out = testutil::send(s, 0x52, {CMD_OSCCAL, 0});
    cmdtest::expectSimpleResponse(out, 0x52, CMD_OSCCAL, STATUS_CMD_FAILED);
    CHECK(!hasHardwareActivity());
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_JTAG);
    CHECK_EQ((int)s.jtagActiveVariant, (int)XPRG_JTAG_VARIANT_CLASSIC);
  }
}
