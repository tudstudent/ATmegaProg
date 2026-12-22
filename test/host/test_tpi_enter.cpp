/*
  test_tpi_enter.cpp
  TPI physical entry/leave tests using the bit-level FakeTpiTarget: VCC/RESET
  sequencing (150 ms low, RESET high, VCC high, 150 ms, RESET low, 10 ms,
  32 high TPIDATA clocks), TPIPCR=0x07, TPIIR identity 0x80, SKEY sequence,
  bounded TPISR NVMEN polling, failure cleanup, and LEAVE pin/state reset.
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

using namespace xprogtest;
using cmdtest::expectSimpleResponse;
using cmdtest::fresh;

namespace {

std::vector<uint8_t> expectedEnterBytes() {
  return {0xC2, 0x07,  // SSTCS TPIPCR <- 0x07
          0x8F,        // SLDCS TPIIR
          0xE0,        // SKEY
          0xFF, 0x88, 0xD8, 0xCD, 0x45, 0xAB, 0x89, 0x12,
          0x80};       // SLDCS TPISR poll (NVMEN ready first poll)
}

std::vector<uint8_t> expectedKey() {
  return {0xFF, 0x88, 0xD8, 0xCD, 0x45, 0xAB, 0x89, 0x12};
}

}  // namespace

TEST_CASE(tpi_enter_success_sequence_pins_and_key) {
  Session s = fresh();
  FakeTpiTarget target;
  std::vector<uint8_t> out = testutil::send(
      s, 0x10, {CMD_XPROG_SETMODE, XPRG_MODE_TPI});
  expectSimpleResponse(out, 0x10, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  target.attach();
  hosthal::clearEvents();

  out = testutil::send(s, 0x11, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, 0x11, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_TPI);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_TPI);
  CHECK_EQ(target.txFramingErrors(), 0);
  CHECK_BYTES_EQ(target.receivedBytes(), expectedEnterBytes());
  CHECK_BYTES_EQ(target.keyBytes(), expectedKey());
  CHECK(target.keyMatched());
  CHECK(target.nvmen());
  CHECK_EQ((int)target.tpipcr(), 0x07);
  CHECK_EQ(target.tpipcrWrites(), 1);
  CHECK_EQ(target.tpiSrReads(), 1);
  CHECK_EQ(target.entrySetupClocks(), 32);
  CHECK_EQ(target.responseBytesQueued(), 2);  // TPIIR + TPISR
  CHECK_EQ(target.nvmcsrReads(), 0);

  // Entry timing and order: [VCC low] -> 150 ms -> RESET high -> [VCC high]
  // -> 150 ms -> RESET low -> 10 ms -> 32 high-data clocks. On bare the VCC
  // and GND logical pins are no-op placeholders (external supply/common GND).
  const int vccLow = findPinWrite(XPROG_PIN_VCC, false);
  const int d150a = findDelayMs(150);
  const int resetHigh = findPinWrite(XPROG_PIN_RESET, true);
  const int vccHigh = findPinWrite(XPROG_PIN_VCC, true);
  const int d150b = findDelayMs(150, d150a >= 0 ? (size_t)d150a + 1 : 0);
  const int resetLow =
      findPinWrite(XPROG_PIN_RESET, false, resetHigh >= 0 ? (size_t)resetHigh + 1 : 0);
  const int d10 = findDelayMs(10);
  CHECK(d150a >= 0);
  CHECK(resetHigh > d150a);
  CHECK(d150b > resetHigh);
  CHECK(resetLow > d150b);
  CHECK(d10 > resetLow);
  CHECK_EQ(countMs(150), 2);
  CHECK_EQ(countMs(10), 1);
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  CHECK(vccLow >= 0);
  CHECK(d150a > vccLow);
  CHECK(vccHigh > resetHigh);
  CHECK(d150b > vccHigh);
  CHECK(pinDdrBit(XPROG_PIN_GND));
  CHECK(!pinLevelAt(-1, XPROG_PIN_GND));
  CHECK(pinDdrBit(XPROG_PIN_VCC));
  CHECK(pinLevelAt(-1, XPROG_PIN_VCC));
#else
  CHECK_EQ(vccLow, -1);
  CHECK_EQ(vccHigh, -1);
  CHECK(!pinMapped(XPROG_PIN_VCC));
  CHECK(!pinMapped(XPROG_PIN_GND));
  CHECK(!pinDdrBit(XPROG_PIN_VCC));
  CHECK(!pinDdrBit(XPROG_PIN_GND));
#endif
  // Final pin state: RESET/CLK outputs (RESET low/active, CLK low), DATA
  // released to input pull-up after the last byte.
  CHECK(pinDdrBit(XPROG_PIN_RESET));
  CHECK(!pinLevelAt(-1, XPROG_PIN_RESET));
  CHECK(pinDdrBit(XPROG_PIN_CLK));
  CHECK(!pinLevelAt(-1, XPROG_PIN_CLK));
  CHECK(!pinDdrBit(XPROG_PIN_DATA));
}

TEST_CASE(tpi_enter_identity_failure_and_cleanup) {
  Session s = fresh();
  FakeTpiTarget target;
  target.setIdentity(0x00);
  std::vector<uint8_t> out = testutil::send(
      s, 0x20, {CMD_XPROG_SETMODE, XPRG_MODE_TPI});
  expectSimpleResponse(out, 0x20, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  target.attach();
  hosthal::clearEvents();

  out = testutil::send(s, 0x21, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, 0x21, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_FAILED);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ(target.txFramingErrors(), 0);
  CHECK_BYTES_EQ(target.receivedBytes(),
                 (std::vector<uint8_t>{0xC2, 0x07, 0x8F}));
  CHECK(target.keyBytes().empty());
  CHECK_EQ(target.tpiSrReads(), 0);
  // Failure cleanup releases DATA/CLK and drives RESET high (inactive).
  CHECK(!pinDdrBit(XPROG_PIN_DATA));
  CHECK(!pinDdrBit(XPROG_PIN_CLK));
  CHECK(pinDdrBit(XPROG_PIN_RESET));
  CHECK(pinLevelAt(-1, XPROG_PIN_RESET));
}

TEST_CASE(tpi_enter_identity_phy_error_fails) {
  // Parity error on the identity response -> FAILED, no SKEY sent.
  Session s = fresh();
  FakeTpiTarget target;
  target.attach();
  std::vector<uint8_t> out = testutil::send(
      s, 0x24, {CMD_XPROG_SETMODE, XPRG_MODE_TPI});
  expectSimpleResponse(out, 0x24, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  target.corruptNextParity();
  out = testutil::send(s, 0x25, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, 0x25, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_FAILED);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK(target.keyBytes().empty());
  CHECK_EQ(target.tpiSrReads(), 0);
}

TEST_CASE(tpi_enter_nvmen_timeout_bounded) {
  Session s = fresh();
  FakeTpiTarget target;
  target.setNvmenAllowed(false);
  std::vector<uint8_t> out = testutil::send(
      s, 0x30, {CMD_XPROG_SETMODE, XPRG_MODE_TPI});
  expectSimpleResponse(out, 0x30, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  target.attach();
  hosthal::clearEvents();

  out = testutil::send(s, 0x31, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, 0x31, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_TIMEOUT);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ(target.txFramingErrors(), 0);
  CHECK(target.keyMatched());
  CHECK_BYTES_EQ(target.keyBytes(), expectedKey());
  // 100 TPISR polls (ScratchMonkey bound) + 3 init bytes + SKEY + 8 key bytes.
  CHECK_EQ(target.tpiSrReads(), 100);
  CHECK_EQ(target.receivedBytes().size(), (size_t)(3 + 9 + 100));
  CHECK_EQ(target.responseBytesQueued(), 1 + 100);
  // Cleanup releases DATA/CLK and drives RESET high.
  CHECK(!pinDdrBit(XPROG_PIN_DATA));
  CHECK(!pinDdrBit(XPROG_PIN_CLK));
  CHECK(pinDdrBit(XPROG_PIN_RESET));
  CHECK(pinLevelAt(-1, XPROG_PIN_RESET));
}

TEST_CASE(tpi_leave_sends_no_frames_and_resets_pins) {
  Session s = fresh();
  FakeTpiTarget target;
  enterTpi(s, target, 0x40);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_TPI);
  const size_t framesBefore = target.receivedBytes().size();
  const int responsesBefore = target.responseBytesQueued();
  const int clocksBefore = target.readClocks();

  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0x42, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  expectXprog(out, 0x42, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_TPI);
  CHECK_EQ(target.receivedBytes().size(), framesBefore);
  CHECK_EQ(target.responseBytesQueued(), responsesBefore);
  CHECK_EQ(target.readClocks(), clocksBefore);
  CHECK_EQ(target.txFramingErrors(), 0);

  // Stop: RESET high, DATA/CLK released as inputs, no protocol frames.
  CHECK(pinDdrBit(XPROG_PIN_RESET));
  CHECK(pinLevelAt(-1, XPROG_PIN_RESET));
  CHECK(!pinDdrBit(XPROG_PIN_DATA));
  CHECK(!pinDdrBit(XPROG_PIN_CLK));
  CHECK(!pinLevelAt(-1, XPROG_PIN_CLK));
}

TEST_CASE(tpi_write_reset_no_low_glitch_around_discharge_sink) {
  Session s = fresh();
  FakeTpiTarget target;
  enterTpi(s, target, 0x40);
  std::vector<uint8_t> out = testutil::send(
      s, 0x42, {CMD_SET_PARAMETER, PARAM_DISCHARGEDELAY, 10});
  expectSimpleResponse(out, 0x42, CMD_SET_PARAMETER, STATUS_CMD_OK);
  hosthal::clearEvents();
  out = testutil::send(s, 0x43, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  expectXprog(out, 0x43, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);

  uint8_t resetPort = 0, resetMask = 0;
  CHECK(frontendLogicalPin(XPROG_PIN_RESET, resetPort, resetMask));
  const std::vector<hosthal::Event>& ev = hosthal::events();
  const int delayIdx = findDelayMs(10);
  CHECK(delayIdx >= 0);
  // Sink off = first DDR write on the discharge pin clearing DISCHARGE_MASK
  // after the 10 ms discharge delay.
  int sinkOff = -1;
  for (int i = delayIdx + 1; i < (int)ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DdrWrite &&
        ev[i].a == DISCHARGE_PORT &&
        (ev[i].b & DISCHARGE_MASK) == 0) {
      sinkOff = i;
      break;
    }
  }
  CHECK(sinkOff >= 0);
  // Replay the RESET pin from the start: from the sink-off event onwards it
  // must never be actively driven low (DDR output with PORT latch 0), and
  // the high latch write must precede the DDR output enable.
  bool ddrOut = false;
  bool latch = false;
  bool sawHighLatchBeforeDdr = false;
  bool activeAfterSinkOff = false;
  for (int i = 0; i < (int)ev.size(); i++) {
    const hosthal::Event& e = ev[i];
    if (e.type == hosthal::EventType::PortWrite && e.a == resetPort) {
      latch = (e.b & resetMask) != 0;
    } else if (e.type == hosthal::EventType::DdrWrite &&
               e.a == resetPort) {
      ddrOut = (e.b & resetMask) != 0;
    }
    if (i >= sinkOff && ddrOut) {
      activeAfterSinkOff = true;
      // DDR enabled after sink-off: latch must hold the intended high level,
      // never the opposite/low level (glitch).
      CHECK(latch);
      if (latch) sawHighLatchBeforeDdr = true;
    }
  }
  CHECK(activeAfterSinkOff);
  CHECK(sawHighLatchBeforeDdr);
  CHECK(pinDdrBit(XPROG_PIN_RESET));
  CHECK(pinLevelAt(-1, XPROG_PIN_RESET));
}

TEST_CASE(tpi_enter_malformed_and_unattached_validation) {
  Session s = fresh();
  std::vector<uint8_t> out = testutil::send(
      s, 0x50, {CMD_XPROG_SETMODE, XPRG_MODE_TPI});
  expectSimpleResponse(out, 0x50, CMD_XPROG_SETMODE, STATUS_CMD_OK);

  // ENTER is fixed-length [0x50, 0x01]; trailing bytes are ignored.
  // Wrong mode/length validation belongs to the wrapper; here verify that
  // extra bytes still enter cleanly with a fake target attached.
  FakeTpiTarget target;
  target.attach();
  out = testutil::send(s, 0x51,
                       {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE, 0xAA, 0xBB});
  expectXprog(out, 0x51, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_TPI);
}
