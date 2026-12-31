/*
  test_hvpp_hardware_baseline.cpp
  BASELINE hardware-facing flows for the command handlers over the fake HAL:
  HVPP enter/leave sequencing and pin state on the bare fixed-signal fixture
  (D39/D40, XTAL1 pulses, reset delays), READ_SIGNATURE_PP, PROGRAM_FLASH_PP
  page/commit tracing, shield IDC06 ISP enter/leave and shield HV fault path.
  No protocol fixes here: see test_commands_baseline.cpp header.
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

using cmdtest::countBitTransitions;
using cmdtest::expectSimpleResponse;
using cmdtest::findPortWrite;
using cmdtest::fresh;
using cmdtest::hasEvent;
using cmdtest::hasHardwareActivity;

TEST_CASE(commands_hvpp_program_flash_page_trace) {
  Session s = fresh();
  s.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::clearEvents();
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  const uint8_t rdyPort = HAL_PORTL;   // logical pin 16 -> port L bit 0
  const uint8_t rdyMask = 0x01;
  const uint8_t pagelPort = HAL_PORTK; // logical pin 9 -> port K bit 1
  const uint8_t pagelMask = 0x02;
  const uint8_t wrPort = HAL_PORTK;    // logical pin 15 -> port K bit 7
  const uint8_t wrMask = 0x80;
#else
  const uint8_t rdyPort = HAL_PORTC;   // RDY/BSY PC7
  const uint8_t rdyMask = 0x80;
  const uint8_t pagelPort = HAL_PORTC; // PAGEL PC1
  const uint8_t pagelMask = 0x02;
  const uint8_t wrPort = HAL_PORTC;    // WR PC5
  const uint8_t wrMask = 0x20;
#endif
  hosthal::driveExternal(rdyPort, rdyMask, rdyMask);

  std::vector<uint8_t> out =
      testutil::send(s, 0x1D, {CMD_ENTER_PROGMODE_PP, 10, 0, 6, 0, 0, 0, 0});
  expectSimpleResponse(out, 0x1D, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);

  out = testutil::send(s, 0x1E, {CMD_LOAD_ADDRESS, 0x00, 0x00, 0x01, 0x00});
  expectSimpleResponse(out, 0x1E, CMD_LOAD_ADDRESS, STATUS_CMD_OK);

  hosthal::clearEvents();
  // Page mode (bit0) + commit (bit7); size 4 -> two flash words; pollTimeout 5.
  out = testutil::send(s, 0x1F,
                       {CMD_PROGRAM_FLASH_PP, 0x00, 0x04, 0x81, 0x05,
                        0x11, 0x22, 0x33, 0x44});
  expectSimpleResponse(out, 0x1F, CMD_PROGRAM_FLASH_PP, STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0x102);  // += size/2
  CHECK_EQ(countBitTransitions(pagelPort, pagelMask), 4);  // 2 pulses x rise/fall
  // WR is high after enter; count edges from initial high level.
  CHECK_EQ(countBitTransitions(wrPort, wrMask, 0, (size_t)-1, true), 2);  // 1 commit pulse
  CHECK(!hasEvent(hosthal::EventType::DelayUs, 10));       // RDY high: no poll loop
  // commitWrite with pulseWidth 0 uses a 1 us pulse delay between WR low and
  // high; the stack-driven commit also settles 1 us after applying kCommitData,
  // so two 1 us delays appear between the WR edges.
  int wrLow = findPortWrite(wrPort, wrMask, 0);
  CHECK(wrLow >= 0);
  int wrHigh = findPortWrite(wrPort, wrMask, wrMask, (size_t)wrLow + 1);
  CHECK(wrHigh > wrLow);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  int us1 = 0;
  for (size_t i = (size_t)wrLow + 1; i < (size_t)wrHigh && i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayUs && ev[i].a == 1) us1++;
  }
  CHECK_EQ(us1, 2);

  // Word/byte mode (mode bit0 == 0, e.g. ATtiny28): accepted; mode bit7=0
  // loads address/data bytes without WR pulses, pagel is not used.
  hosthal::clearEvents();
  out = testutil::send(s, 0x20,
                       {CMD_PROGRAM_FLASH_PP, 0x00, 0x04, 0x00, 0x05,
                        0x55, 0x66, 0x77, 0x88});
  expectSimpleResponse(out, 0x20, CMD_PROGRAM_FLASH_PP, STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0x104);
  CHECK_EQ(countBitTransitions(pagelPort, pagelMask), 0);
  CHECK_EQ(countBitTransitions(wrPort, wrMask, 0, (size_t)-1, true), 0);
  CHECK(hasHardwareActivity());

  // Last-page flag (bit6) without commit: load + loadCommand(0x00), no WR pulse.
  hosthal::clearEvents();
  out = testutil::send(s, 0x21, {CMD_PROGRAM_FLASH_PP, 0x00, 0x02, 0x41, 0x05, 0xA1, 0xB2});
  expectSimpleResponse(out, 0x21, CMD_PROGRAM_FLASH_PP, STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0x105);
  CHECK_EQ(countBitTransitions(pagelPort, pagelMask), 2);
  CHECK_EQ(countBitTransitions(wrPort, wrMask, 0, (size_t)-1, true), 0);
}


#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560

TEST_CASE(commands_baseline_bare_accepts_isp_and_hvsp_enter) {
  // Bare direct-wired frontend now enables ISP (D50-D53) and HVSP (D44-D49/
  // A8 + D39/D40 reset driver) with external target VCC.
  Session s = fresh();
  s.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();
  hosthal::setSpiFixedResponse(0x53);
  s.PARAM_SCK_DURATION_VAL = 0;  // hardware-capable 1 MHz SPI divider
  std::vector<uint8_t> out = testutil::send(
      s, 0x20, {CMD_ENTER_PROGMODE_ISP, 200, 100, 25, 2, 0, 0x53, 3, 0xAC, 0x53, 0, 0});
  expectSimpleResponse(out, 0x20, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_ISP);
  CHECK_EQ(s.targetISP, true);  // bare always uses IDC06-style hardware SPI
  CHECK_BYTES_EQ(hosthal::spiMosiLog(),
                 (std::vector<uint8_t>{0xAC, 0x53, 0x00, 0x00}));
  out = testutil::send(s, 0x21, {CMD_LEAVE_PROGMODE_ISP, 0, 0});
  expectSimpleResponse(out, 0x21, CMD_LEAVE_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK((int)hosthal::spiEndCount() >= 1);

  hosthal::clearEvents();
  out = testutil::send(s, 0x22, {CMD_ENTER_PROGMODE_HVSP, 10, 0, 6, 1, 0, 0, 0, 7});
  expectSimpleResponse(out, 0x22, CMD_ENTER_PROGMODE_HVSP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_HVSP);
  CHECK_EQ((int)s.currentMCUpackage, (int)ATMEGAPROG_BARE_HVSP_PACKAGE);
  out = testutil::send(s, 0x23, {CMD_LEAVE_PROGMODE_HVSP});
  expectSimpleResponse(out, 0x23, CMD_LEAVE_PROGMODE_HVSP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
}

TEST_CASE(commands_baseline_hvpp_enter_trace_read_signature_and_leave_bare) {
  Session s = fresh();
  s.currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE;
  frontendInit();              // as appInit() does on the real fixture
  hosthal::clearEvents();
  hosthal::driveExternal(HAL_PORTC, 0x80, 0x80);  // RDY/BSY (PC7) high

  std::vector<uint8_t> out =
      testutil::send(s, 0x30, {CMD_ENTER_PROGMODE_PP, 10, 0, 5, 0, 0, 1, 5});
  expectSimpleResponse(out, 0x30, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_HVPP);
  CHECK_EQ((int)s.STKError, 0);
  CHECK_EQ((int)s.STKP_stabDelay, 10);
  CHECK_EQ((int)s.STKP_progModeDelay, 0);
  CHECK_EQ((int)s.STKP_latchCycles, 5);
  CHECK_EQ((int)s.STKP_toggleVtg, 0);
  CHECK_EQ((int)s.STKP_powerOffDelay, 0);
  CHECK_EQ((int)s.STKP_resetDelayMs, 1);
  CHECK_EQ((int)s.STKP_resetDelayUs, 5);

  // Final pin/port state after HVPP entry on the bare fixture.
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), 0x04);  // D39=1, D40=0
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTG), 0x06);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0xFF);   // data bus output restored
  CHECK_EQ((int)hosthal::portReg(HAL_PORTA), 0x00);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTC), 0x7F);   // controls output, RDY input
  // Post-entry kDone low idle pattern 0x6e -> PORTC bits: XA1=PC2, XA0=PC3,
  // WR=PC5, OE=PC6 high = 0x6C (PAGEL=0, BS2=0, BS1=0); RDY PC7 untouched.
  CHECK_EQ((int)hosthal::portReg(HAL_PORTC), 0x6C);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTD), 0x80);   // XTAL1 output
  CHECK_EQ((int)hosthal::portReg(HAL_PORTD), 0x00);  // XTAL1 parked low

  // Ordering: D40 release -> 2 us dead time -> D39 high; XTAL1 pulses happen
  // while RESET is low before 12 V; resetDelayMs (1 ms) + resetDelayUs*10
  // (50 us) are applied between VTG on/XTAL pulses and RESET high (+12 V).
  const std::vector<hosthal::Event>& ev = hosthal::events();
  int hvOn = findPortWrite(HAL_PORTG, 0x06, 0x04);
  CHECK(hvOn >= 2);
  if (hvOn >= 2) {
    CHECK(ev[hvOn - 1].type == hosthal::EventType::DelayUs);
    CHECK_EQ((int)ev[hvOn - 1].a, 2);
    CHECK(ev[hvOn - 2].type == hosthal::EventType::PortWrite);
    CHECK_EQ((int)ev[hvOn - 2].a, (int)HAL_PORTG);
    CHECK_EQ((int)ev[hvOn - 2].b, 0x00);
  }
  // latchCycles 5 is honored exactly -> 5 XTAL1 pulses = 10 edges before 12 V.
  CHECK_EQ(countBitTransitions(HAL_PORTD, 0x80, 0, hvOn >= 0 ? (size_t)hvOn : 0), 10);
  // RSTDELAY occurs before HV-on (between VTG on and RESET high).
  CHECK(hasEvent(hosthal::EventType::DelayMs, 1, 0, hvOn >= 0 ? (size_t)hvOn : 0));
  CHECK(hasEvent(hosthal::EventType::DelayUs, 50, 0, hvOn >= 0 ? (size_t)hvOn : 0));
  // No reset delays repeat after 12 V (only the 10 us HV-apply settle).
  CHECK(!hasEvent(hosthal::EventType::DelayMs, 1, hvOn >= 0 ? (size_t)hvOn + 1 : 0));
  CHECK(!hasEvent(hosthal::EventType::DelayUs, 50, hvOn >= 0 ? (size_t)hvOn + 1 : 0));

  // First XTAL1 rising edge occurs while RESET is still low (D40=1, D39=0).
  int firstXtal = findPortWrite(HAL_PORTD, 0x80, 0x80);
  CHECK(firstXtal > 0);
  if (firstXtal > 0) {
    int lastG = -1;
    for (int i = firstXtal - 1; i >= 0; i--) {
      if (ev[i].type == hosthal::EventType::PortWrite && ev[i].a == HAL_PORTG) {
        lastG = i;
        break;
      }
    }
    CHECK(lastG >= 0);
    if (lastG >= 0) CHECK_EQ((int)(ev[lastG].b & 0x06), 0x02);
  }
  // D39 (12 V) and D40 (sink) are never driven high together.
  for (const hosthal::Event& e : ev) {
    if (e.type == hosthal::EventType::PortWrite && e.a == HAL_PORTG) {
      CHECK((e.b & 0x06) != 0x06);
    }
  }

  // READ_SIGNATURE_PP: target drives the data bus; signature[0..2] stored.
  const uint8_t sig[3] = {0x1E, 0x96, 0x02};
  for (uint8_t idx = 0; idx < 3; idx++) {
    hosthal::driveExternal(HAL_PORTA, 0xFF, sig[idx]);
    out = testutil::send(s, (uint8_t)(0x31 + idx), {CMD_READ_SIGNATURE_PP, idx});
    CHECK(testutil::frameIsValid(out));
    CHECK_EQ((int)testutil::frameSeq(out), (int)(uint8_t)(0x31 + idx));
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{CMD_READ_SIGNATURE_PP, STATUS_CMD_OK, sig[idx]}));
    CHECK_EQ((int)s.signature[idx], (int)sig[idx]);
  }
  // Index > 2 is still read and returned but not stored.
  hosthal::driveExternal(HAL_PORTA, 0xFF, 0x77);
  out = testutil::send(s, 0x34, {CMD_READ_SIGNATURE_PP, 3});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_SIGNATURE_PP, STATUS_CMD_OK, 0x77}));
  CHECK_EQ((int)s.signature[0], 0x1E);
  CHECK_EQ((int)s.signature[1], 0x96);
  CHECK_EQ((int)s.signature[2], 0x02);

  // LEAVE_PROGMODE_PP returns to safe idle and releases bus/control pins.
  out = testutil::send(s, 0x35, {CMD_LEAVE_PROGMODE_PP});
  expectSimpleResponse(out, 0x35, CMD_LEAVE_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ(s.newClear, true);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), 0x02);  // D39=0, D40=1
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTG), 0x06);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTA), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTC), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTC), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTD), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTD), 0);
}

#endif  // ATMEGAPROG_FRONTEND_BARE_MEGA2560

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

TEST_CASE(commands_baseline_shield_enter_leave_isp_idc06) {
  Session s = fresh();
  CHECK_EQ((int)s.currentMCUpackage, 0);
  hosthal::setSpiFixedResponse(0x53);
  s.PARAM_SCK_DURATION_VAL = 0;  // hardware-capable 1 MHz SPI divider

  std::vector<uint8_t> out = testutil::send(
      s, 0x40, {CMD_ENTER_PROGMODE_ISP, 200, 100, 25, 32, 0, 0x53, 3, 0xAC, 0x53, 0, 0});
  expectSimpleResponse(out, 0x40, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ(s.targetISP, true);  // IDC06 hardware SPI path
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_ISP);
  CHECK_EQ((int)s.STKError, 0);
  CHECK_EQ((int)s.STKP_timeout, 200);
  CHECK_EQ((int)s.STKP_stabDelay, 100);
  CHECK_EQ((int)s.STKP_cmdexeDelay, 25);
  CHECK_EQ((int)s.STKP_synchLoops, 32);
  CHECK_EQ((int)s.STKP_byteDelay, 0);
  CHECK_EQ((int)s.STKP_pollValue, 0x53);
  CHECK_EQ((int)s.STKP_pollIndex, 3);

  CHECK_EQ(hosthal::spiBeginCount(), 1);
  CHECK_EQ(hosthal::spiBeginTransactionCount(), 1);
  CHECK_EQ(hosthal::spiEndCount(), 0);
  CHECK_EQ(hosthal::spiMosiLog().size(), (size_t)4);
  CHECK_BYTES_EQ(hosthal::spiMosiLog(),
                 (std::vector<uint8_t>{0xAC, 0x53, 0x00, 0x00}));
  CHECK_BYTES_EQ(hosthal::spiMisoLog(),
                 (std::vector<uint8_t>{0x53, 0x53, 0x53, 0x53}));
  CHECK(hasEvent(hosthal::EventType::DelayMs, 20));

  // IDC06 schematic mapping: SCK=logical 41=PB1, MOSI=42=PB2, MISO=43=PB3
  // (true ATmega2560 hardware SPI pins) and RESET=logical 44=PB4/D10 (via
  // 4053 U2 Z1). Only the GPIO reset pin is driven by zifMode; hardware SPI
  // owns PB1/PB2/PB3. Reset (PB4) is output low, PB1..PB3 untouched here.
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB) & 0x1E, 0x10);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB) & 0x1E, 0x00);

  out = testutil::send(s, 0x41, {CMD_LEAVE_PROGMODE_ISP, 0, 0});
  expectSimpleResponse(out, 0x41, CMD_LEAVE_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ(s.newClear, true);
  CHECK_EQ(hosthal::spiEndCount(), 1);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB), 0);
}

TEST_CASE(commands_baseline_shield_enter_pp_fault_path) {
  Session s = fresh();
  s.currentMCUpackage = 1;  // ATmega328 shield profile
  hosthal::setPinInput(VPP_CSENSE, true);  // D2 high = 12 V current-sense fault

  std::vector<uint8_t> out =
      testutil::send(s, 0x42, {CMD_ENTER_PROGMODE_PP, 10, 0, 6, 0, 0, 0, 0});
  expectSimpleResponse(out, 0x42, CMD_ENTER_PROGMODE_PP, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_ENTER_PROGMODE_PP);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ((int)hosthal::pinOut(HVxP_ON_12V), (int)HAL_HIGH);  // 12 V off
  // HV_apply(currentMCU.HVPP = 1): SEL A=1, B=1, C=0.
  CHECK_EQ((int)hosthal::pinOut(SELA), 1);
  CHECK_EQ((int)hosthal::pinOut(SELB), 1);
  CHECK_EQ((int)hosthal::pinOut(SELC), 0);
  // Fault path released ZIF pins through setupHVxP(false), then actively
  // drives the selected ZIF RESET pin low (failed-entry cleanup).
  {
    const hvpptest::PinRef rp = hvpptest::logicalPin(s.currentMCU.RESET);
    CHECK_EQ((int)(hosthal::ddrReg(rp.port) & rp.mask), (int)rp.mask);
    CHECK_EQ((int)(hosthal::portReg(rp.port) & rp.mask), 0);
    for (uint8_t p : {HAL_PORTF, HAL_PORTK, HAL_PORTL, HAL_PORTC, HAL_PORTA, HAL_PORTB}) {
      const uint8_t expectedDdr = (p == rp.port) ? rp.mask : 0;
      CHECK_EQ((int)hosthal::ddrReg(p), (int)expectedDdr);
    }
  }
}

#endif  // ATMEGAPROG_FRONTEND_SHIELD
