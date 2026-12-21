/*
  test_stk500v2_completeness.cpp
  STK500v2 general-command / entry-timing completeness tests (both frontends):
  - CMD_SET_DEVICE_PARAMETERS (0x04): exact 21-byte body validation, full
    field storage in Session, malformed frames rejected without mutation;
  - CMD_OSCCAL (0x05): AVR053 calibration handshake on MOSI/MISO (success
    8-toggle pattern, timeout, MISO-low failure, malformed/conflict rejection,
    active-ISP transition, pin/clock cleanup);
  - CMD_FIRMWARE_UPGRADE (0x07): exact magic/length validation and honest
    STATUS_CMD_FAILED (no bootloader jump / no pin activity);
  - PARAM_DATA live HVPP bus sampling;
  - ISP ENTER stabDelay/cmdexeDelay/byteDelay and LEAVE preDelay/postDelay;
  - PARAM_DISCHARGEDELAY reset-toggle timing in XPROG TPI entry/leave.
*/

#include <cstring>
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
#include "isp_test_utils.h"
#include "xprog_test_utils.h"
#include "fake_tpi_target.h"

using cmdtest::expectSimpleResponse;
using cmdtest::fresh;
using cmdtest::hasHardwareActivity;

namespace {

int findDelayMs(uint32_t ms, size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayMs && ev[i].a == ms) {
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

int countDelayUs(uint32_t us) {
  int n = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::DelayUs && e.a == us) n++;
  }
  return n;
}

int findSpiTransfer(size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::SpiTransfer) return (int)i;
  }
  return -1;
}

int lastHardwareEventIndex() {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (int i = (int)ev.size() - 1; i >= 0; i--) {
    switch (ev[i].type) {
      case hosthal::EventType::PortWrite:
      case hosthal::EventType::DdrWrite:
      case hosthal::EventType::PinMode:
      case hosthal::EventType::DigitalWrite:
      case hosthal::EventType::DelayUs:
      case hosthal::EventType::DelayMs:
      case hosthal::EventType::SpiTransfer:
      case hosthal::EventType::SpiBegin:
      case hosthal::EventType::SpiBeginTransaction:
      case hosthal::EventType::SpiEnd:
        return i;
      default:
        break;
    }
  }
  return -1;
}

bool pinDdrBit(uint8_t lp) {
  uint8_t port = 0, mask = 0;
  if (!frontendLogicalPin(lp, port, mask)) return false;
  return (hosthal::ddrReg(port) & mask) != 0;
}

void idcIspPins(uint8_t& resetPin, uint8_t& mosiPin, uint8_t& misoPin,
                uint8_t& sckPin) {
  resetPin = IDC06_PIN_RESET;
  mosiPin = IDC06_PIN_MOSI;
  misoPin = IDC06_PIN_MISO;
  sckPin = IDC06_PIN_SCK;
}

void queueOscCalSuccess(uint8_t misoPin) {
  uint8_t port = 0, mask = 0;
  CHECK(frontendLogicalPin(misoPin, port, mask));
  // Baseline read (pull-up high), then 8 alternating samples = 8 transitions.
  hosthal::queuePinReads(port, mask, {1, 0, 1, 0, 1, 0, 1, 0, 1});
}

int findDischargeWrite(bool on, size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    const hosthal::Event& e = ev[i];
    if (e.type == hosthal::EventType::PortWrite && e.a == DISCHARGE_PORT &&
        (((e.b & DISCHARGE_MASK) != 0) == on)) {
      return (int)i;
    }
  }
  return -1;
}

int findDischargeDdr(bool output, size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    const hosthal::Event& e = ev[i];
    if (e.type == hosthal::EventType::DdrWrite && e.a == DISCHARGE_PORT &&
        (((e.b & DISCHARGE_MASK) != 0) == output)) {
      return (int)i;
    }
  }
  return -1;
}

}  // namespace

TEST_CASE(general_set_device_parameters_roundtrip_and_validation) {
  Session s = fresh();
  CHECK_EQ(s.deviceParamsLoaded, false);

  // Exact 21-byte body: cmd + 20-byte AVR061/AVR068 structure.
  std::vector<uint8_t> body = {
      CMD_SET_DEVICE_PARAMETERS,
      0x41, 0x02, 0x01, 0x01, 0x01, 0x01, 0x01, 0x03,
      0xA5, 0x5A, 0x11, 0x22, 0x01, 0x00, 0x04, 0x00,
      0x00, 0x04, 0x00, 0x00};
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(s, 0x90, body);
  expectSimpleResponse(out, 0x90, CMD_SET_DEVICE_PARAMETERS, STATUS_CMD_OK);
  CHECK(!hasHardwareActivity());
  CHECK_EQ((int)s.STKError, 0);
  CHECK_EQ(s.deviceParamsLoaded, true);
  CHECK_EQ((int)s.deviceCode, 0x41);
  CHECK_EQ((int)s.deviceRevision, 0x02);
  CHECK_EQ((int)s.deviceProgType, 0x01);
  CHECK_EQ((int)s.deviceParMode, 0x01);
  CHECK_EQ((int)s.devicePolling, 0x01);
  CHECK_EQ((int)s.deviceSelfTimed, 0x01);
  CHECK_EQ((int)s.deviceLockBytes, 0x01);
  CHECK_EQ((int)s.deviceFuseBytes, 0x03);
  CHECK_EQ((int)s.deviceFlashPollVal1, 0xA5);
  CHECK_EQ((int)s.deviceFlashPollVal2, 0x5A);
  CHECK_EQ((int)s.deviceEepromPollVal1, 0x11);
  CHECK_EQ((int)s.deviceEepromPollVal2, 0x22);
  CHECK_EQ((int)s.devicePageSize, 0x0100);
  CHECK_EQ((int)s.deviceEepromSize, 0x0400);
  CHECK_EQ(s.deviceFlashSize, (uint32_t)0x00040000);

  // Truncated and oversized frames fail before touching stored state.
  for (size_t len = 1; len <= 20; len++) {
    std::vector<uint8_t> bad(body.begin(), body.begin() + len);
    bad[0] = CMD_SET_DEVICE_PARAMETERS;
    hosthal::clearEvents();
    out = testutil::send(s, (uint8_t)(0x91 + len), bad);
    expectSimpleResponse(out, (uint8_t)(0x91 + len),
                         CMD_SET_DEVICE_PARAMETERS, STATUS_CMD_FAILED);
    CHECK_EQ((int)s.STKError, CMD_SET_DEVICE_PARAMETERS);
    CHECK(!hasHardwareActivity());
  }
  std::vector<uint8_t> extra = body;
  extra.push_back(0x00);
  hosthal::clearEvents();
  out = testutil::send(s, 0xB0, extra);
  expectSimpleResponse(out, 0xB0, CMD_SET_DEVICE_PARAMETERS, STATUS_CMD_FAILED);
  CHECK(!hasHardwareActivity());
  CHECK_EQ((int)s.deviceCode, 0x41);
  CHECK_EQ((int)s.devicePageSize, 0x0100);
  CHECK_EQ(s.deviceFlashSize, (uint32_t)0x00040000);

  // A second valid frame overwrites all fields and is accepted on both
  // frontends without gating ISP/HVPP/HVSP ENTER.
  std::vector<uint8_t> body2 = {
      CMD_SET_DEVICE_PARAMETERS,
      0x12, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x06,
      0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x80, 0x01, 0x00,
      0x00, 0x02, 0x00, 0x00};
  out = testutil::send(s, 0xB1, body2);
  expectSimpleResponse(out, 0xB1, CMD_SET_DEVICE_PARAMETERS, STATUS_CMD_OK);
  CHECK_EQ((int)s.deviceCode, 0x12);
  CHECK_EQ((int)s.deviceFuseBytes, 0x06);
  CHECK_EQ((int)s.devicePageSize, 0x0080);
  CHECK_EQ((int)s.deviceEepromSize, 0x0100);
  CHECK_EQ(s.deviceFlashSize, (uint32_t)0x00020000);
}

TEST_CASE(general_firmware_upgrade_validation_and_unavailable_status) {
  Session s = fresh();
  s.STKP_address = 0x12345678;

  // Exact AVR068 frame: cmd + 10-byte "fwupgrade" field (9 chars + NUL).
  const std::vector<uint8_t> valid = {
      CMD_FIRMWARE_UPGRADE, 'f', 'w', 'u', 'p', 'g', 'r', 'a', 'd', 'e', 0};
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(s, 0x40, valid);
  expectSimpleResponse(out, 0x40, CMD_FIRMWARE_UPGRADE, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_FIRMWARE_UPGRADE);
  CHECK(!hasHardwareActivity());
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ(s.STKP_address, (uint32_t)0x12345678);

  // Malformed/truncated/wrong-magic frames also fail cleanly, no activity.
  const std::vector<std::vector<uint8_t> > malformed = {
      {CMD_FIRMWARE_UPGRADE},
      {CMD_FIRMWARE_UPGRADE, 'f', 'w', 'u', 'p', 'g', 'r', 'a', 'd', 'e'},
      {CMD_FIRMWARE_UPGRADE, 'f', 'w', 'u', 'p', 'g', 'r', 'a', 'd', 'X', 0},
      {CMD_FIRMWARE_UPGRADE, 'F', 'w', 'u', 'p', 'g', 'r', 'a', 'd', 'e', 0},
      {CMD_FIRMWARE_UPGRADE, 'f', 'w', 'u', 'p', 'g', 'r', 'a', 'd', 'e', 1},
  };
  uint8_t seq = 0x41;
  for (const std::vector<uint8_t>& body : malformed) {
    hosthal::clearEvents();
    out = testutil::send(s, seq, body);
    expectSimpleResponse(out, seq, CMD_FIRMWARE_UPGRADE, STATUS_CMD_FAILED);
    CHECK_EQ((int)s.STKError, CMD_FIRMWARE_UPGRADE);
    CHECK(!hasHardwareActivity());
    seq++;
  }
  // Oversized valid-magic frame also rejected.
  std::vector<uint8_t> tooLong = valid;
  tooLong.push_back(0);
  hosthal::clearEvents();
  out = testutil::send(s, 0x50, tooLong);
  expectSimpleResponse(out, 0x50, CMD_FIRMWARE_UPGRADE, STATUS_CMD_FAILED);
  CHECK(!hasHardwareActivity());
}

TEST_CASE(general_osccal_success_clock_pins_and_cleanup) {
  Session s = fresh();
  uint8_t resetPin, mosiPin, misoPin, sckPin;
  idcIspPins(resetPin, mosiPin, misoPin, sckPin);
  queueOscCalSuccess(misoPin);
  hosthal::clearEvents();
  const uint64_t t0 = hosthal::nowUs();
  std::vector<uint8_t> out = testutil::send(s, 0x60, {CMD_OSCCAL});
  const uint64_t elapsed = hosthal::nowUs() - t0;
  expectSimpleResponse(out, 0x60, CMD_OSCCAL, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ((int)s.STKError, 0);
  CHECK_EQ(hosthal::calClockStartCount(), 1);
  CHECK_EQ(hosthal::calClockStopCount(), 1);
  CHECK_EQ(hosthal::calClockActive(), false);
  uint8_t mosiPort = 0, mosiMask = 0;
  CHECK(frontendLogicalPin(mosiPin, mosiPort, mosiMask));
  CHECK_EQ((int)hosthal::calClockPort(), (int)mosiPort);
  CHECK_EQ((int)hosthal::calClockMask(), (int)mosiMask);
  // 8 MISO transitions at 5 us sample gap: 8 sample delays = 40 us.
  CHECK_EQ(countDelayUs(5), 8);
  CHECK_EQ(elapsed, (uint64_t)40);
  // Programmer pins released to safe inputs after calibration.
  CHECK(!pinDdrBit(mosiPin));
  CHECK(!pinDdrBit(misoPin));
  CHECK(!pinDdrBit(sckPin));
  CHECK(!pinDdrBit(resetPin));
}

TEST_CASE(general_osccal_timeout_and_miso_low_failure) {
  // No target response: MISO stays pulled high -> 32 ms bounded timeout,
  // 6400 samples * 5 us = 32000 us, FAILED (no fake success).
  {
    Session s = fresh();
    uint8_t resetPin, mosiPin, misoPin, sckPin;
    idcIspPins(resetPin, mosiPin, misoPin, sckPin);
    hosthal::clearEvents();
    const uint64_t t0 = hosthal::nowUs();
    std::vector<uint8_t> out = testutil::send(s, 0x61, {CMD_OSCCAL});
    const uint64_t elapsed = hosthal::nowUs() - t0;
    expectSimpleResponse(out, 0x61, CMD_OSCCAL, STATUS_CMD_FAILED);
    CHECK_EQ((int)s.STKError, CMD_OSCCAL);
    CHECK_EQ(countDelayUs(5), 6400);
    CHECK_EQ(elapsed, (uint64_t)32000);
    CHECK_EQ(hosthal::calClockStartCount(), 1);
    CHECK_EQ(hosthal::calClockStopCount(), 1);
    CHECK(!hasHardwareActivity() == false);  // pin/clock activity occurred
  }
  // Target drives MISO low permanently (AVR053 calibration failure):
  // detected after 32 low samples (160 us) instead of waiting full timeout.
  {
    Session s = fresh();
    uint8_t resetPin, mosiPin, misoPin, sckPin;
    idcIspPins(resetPin, mosiPin, misoPin, sckPin);
    uint8_t port = 0, mask = 0;
    CHECK(frontendLogicalPin(misoPin, port, mask));
    hosthal::driveExternal(port, mask, 0);
    hosthal::clearEvents();
    const uint64_t t0 = hosthal::nowUs();
    std::vector<uint8_t> out = testutil::send(s, 0x62, {CMD_OSCCAL});
    const uint64_t elapsed = hosthal::nowUs() - t0;
    expectSimpleResponse(out, 0x62, CMD_OSCCAL, STATUS_CMD_FAILED);
    CHECK_EQ((int)s.STKError, CMD_OSCCAL);
    CHECK_EQ(countDelayUs(5), 32);
    CHECK_EQ(elapsed, (uint64_t)160);
    CHECK_EQ(hosthal::calClockStartCount(), 1);
    CHECK_EQ(hosthal::calClockStopCount(), 1);
  }
}

TEST_CASE(general_osccal_malformed_conflict_and_active_isp) {
  // Malformed length and conflicting active HV modes reject with no activity.
  {
    Session s = fresh();
    hosthal::clearEvents();
    std::vector<uint8_t> out = testutil::send(s, 0x63, {CMD_OSCCAL, 0});
    expectSimpleResponse(out, 0x63, CMD_OSCCAL, STATUS_CMD_FAILED);
    CHECK_EQ((int)s.STKError, CMD_OSCCAL);
    CHECK(!hasHardwareActivity());

    s.progMode = STK_PROGMODE_HVPP;
    hosthal::clearEvents();
    out = testutil::send(s, 0x64, {CMD_OSCCAL});
    expectSimpleResponse(out, 0x64, CMD_OSCCAL, STATUS_CMD_FAILED);
    CHECK_EQ((int)s.STKError, CMD_OSCCAL);
    CHECK(!hasHardwareActivity());
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_HVPP);
  }
  // Active ISP session: command releases ISP (RESET high), runs AVR053
  // calibration handshake, and leaves clean with progMode NONE.
  {
    Session s = isptest::preparedIsp();
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_ISP);
    const int endBefore = hosthal::spiEndCount();
    uint8_t resetPin, mosiPin, misoPin, sckPin;
    idcIspPins(resetPin, mosiPin, misoPin, sckPin);
    queueOscCalSuccess(misoPin);
    hosthal::clearEvents();
    std::vector<uint8_t> out = testutil::send(s, 0x65, {CMD_OSCCAL});
    expectSimpleResponse(out, 0x65, CMD_OSCCAL, STATUS_CMD_OK);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
    CHECK_EQ(hosthal::spiEndCount(), endBefore + 1);
    CHECK_EQ(hosthal::calClockStartCount(), 1);
    CHECK_EQ(hosthal::calClockStopCount(), 1);
    CHECK(!pinDdrBit(mosiPin));
    CHECK(!pinDdrBit(misoPin));
    CHECK(!pinDdrBit(resetPin));
  }
}

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
TEST_CASE(general_osccal_shield_zif40_package_path) {
  Session s = fresh();
  s.currentMCUpackage = 1;  // ATmega328 shield profile (ZIF40)
  // Populate the shield ZIF40 logical pin positions for package 1 (DIP
  // pins >= 15 are offset onto the ZIF40 upper row, e.g. MOSI=29, MISO=30).
  setupISP(s, 1, true);
  const uint8_t mosiPin = s.ZIF40_PIN_MOSI;
  const uint8_t misoPin = s.ZIF40_PIN_MISO;
  CHECK(mosiPin != 0);
  CHECK(misoPin != 0);
  queueOscCalSuccess(misoPin);
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(s, 0x66, {CMD_OSCCAL});
  expectSimpleResponse(out, 0x66, CMD_OSCCAL, STATUS_CMD_OK);
  CHECK_EQ(hosthal::calClockStartCount(), 1);
  CHECK_EQ(hosthal::calClockStopCount(), 1);
  uint8_t port = 0, mask = 0;
  CHECK(frontendLogicalPin(mosiPin, port, mask));
  CHECK_EQ((int)hosthal::calClockPort(), (int)port);
  CHECK_EQ((int)hosthal::calClockMask(), (int)mask);
  // SetupISP(true) powered ZIF VCC during calibration; cleanup
  // setupISP(false) released all ZIF pins and VCC.
  for (uint8_t lp = 1; lp <= 40; lp++) CHECK(!pinDdrBit(lp));
}
#endif

TEST_CASE(general_get_parameter_data_reads_hvpp_bus) {
  Session s = fresh();
  // No HVPP profile loaded: PARAM_DATA is 0 even if external pins are high.
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0x67, {CMD_GET_PARAMETER, PARAM_DATA});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK, 0}));

  for (uint8_t i = 0; i < 8; i++) s.HVPP.DATA[i] = (uint8_t)(i + 1);
  const uint8_t pattern = 0x5A;
  for (uint8_t i = 0; i < 8; i++) {
    uint8_t port = 0, mask = 0;
    CHECK(frontendLogicalPin((uint8_t)(i + 1), port, mask));
    hosthal::driveExternal(port, mask, ((pattern >> i) & 1) ? mask : 0);
  }
  out = testutil::send(s, 0x68, {CMD_GET_PARAMETER, PARAM_DATA});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK,
                                       pattern}));
}

TEST_CASE(isp_enter_timing_stab_cmdexe_byte_delay) {
  Session s = fresh();
  s.PARAM_SCK_DURATION_VAL = 0;  // hardware-capable 1 MHz SPI divider
  hosthal::setSpiFixedResponse(0x53);
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(
      s, 0x70,
      {CMD_ENTER_PROGMODE_ISP, 200, 3, 4, 2, 5, 0x53, 3,
       0xAC, 0x53, 0x00, 0x00});
  expectSimpleResponse(out, 0x70, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_ISP);
  CHECK_EQ((int)s.STKP_stabDelay, 3);
  CHECK_EQ((int)s.STKP_cmdexeDelay, 4);
  CHECK_EQ((int)s.STKP_byteDelay, 5);

  const int d20 = findDelayMs(20);
  const int d3 = findDelayMs(3);
  const int firstSpi = findSpiTransfer();
  const int d4 = findDelayMs(4);
  const int lastSpi = findSpiTransfer((size_t)firstSpi + 1);
  CHECK(d20 >= 0);
  CHECK(d3 > d20);
  CHECK(firstSpi > d3);
  CHECK(d4 > lastSpi);
  CHECK_EQ(countDelayMs(5), 3);  // between the 4 command bytes
  // Event order of SPI transfers and byteDelay gaps: S,5,S,5,S,5,S.
  std::vector<char> seq;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::SpiTransfer) seq.push_back('S');
    if (e.type == hosthal::EventType::DelayMs && e.a == 5) seq.push_back('5');
  }
  CHECK_EQ((int)seq.size(), 7);
  if (seq.size() == 7) {
    const char expected[7] = {'S', '5', 'S', '5', 'S', '5', 'S'};
    for (int i = 0; i < 7; i++) CHECK_EQ((int)seq[i], (int)expected[i]);
  }
  CHECK_EQ(countDelayUs(100), 2);  // reset pulse low/high phases
  CHECK_EQ(countDelayMs(20), 1);
  CHECK_EQ(countDelayMs(3), 1);
  CHECK_EQ(countDelayMs(4), 1);
}

TEST_CASE(isp_enter_byte_delay_applied_per_synch_loop) {
  Session s = fresh();
  s.PARAM_SCK_DURATION_VAL = 0;  // hardware-capable 1 MHz SPI divider
  hosthal::setSpiFixedResponse(0x00);
  // First sync loop fails (third response 0x00 != 0x53), second succeeds.
  hosthal::queueSpiResponse(
      std::vector<uint8_t>{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x53, 0x00});
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(
      s, 0x71,
      {CMD_ENTER_PROGMODE_ISP, 200, 0, 0, 2, 5, 0x53, 3,
       0xAC, 0x53, 0x00, 0x00});
  expectSimpleResponse(out, 0x71, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ(countDelayMs(5), 6);  // 3 byte gaps * 2 sync loops
  CHECK_EQ(countDelayUs(100), 4);
  CHECK_EQ(findDelayMs(20) >= 0, true);
}

TEST_CASE(isp_leave_predelay_postdelay) {
  // [cmd, preDelay=3, postDelay=4].
  Session s = isptest::preparedIsp();
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0x72, {CMD_LEAVE_PROGMODE_ISP, 3, 4});
  expectSimpleResponse(out, 0x72, CMD_LEAVE_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ(countDelayMs(3), 1);
  CHECK_EQ(countDelayMs(4), 1);
  const int pre = findDelayMs(3);
  const int post = findDelayMs(4);
  CHECK(pre >= 0);
  // preDelay happens before any pin-release hardware activity (only UI/serial
  // trace events may precede it).
  for (int i = 0; i < pre; i++) {
    const hosthal::EventType t = hosthal::events()[i].type;
    CHECK(t == hosthal::EventType::UiCall ||
          t == hosthal::EventType::SerialWrite ||
          t == hosthal::EventType::SerialBegin);
  }
  CHECK_EQ(post, lastHardwareEventIndex());  // postDelay after release
  CHECK(post > pre);
  CHECK_EQ(hosthal::spiEndCount(), 1);

  // Len 2: preDelay only, postDelay defaults to 0.
  Session s2 = isptest::preparedIsp();
  hosthal::clearEvents();
  out = testutil::send(s2, 0x73, {CMD_LEAVE_PROGMODE_ISP, 2});
  expectSimpleResponse(out, 0x73, CMD_LEAVE_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ(countDelayMs(2), 1);
  CHECK_EQ(countDelayMs(4), 0);
  // Len 1 short frame: no delays.
  Session s3 = isptest::preparedIsp();
  hosthal::clearEvents();
  out = testutil::send(s3, 0x74, {CMD_LEAVE_PROGMODE_ISP});
  expectSimpleResponse(out, 0x74, CMD_LEAVE_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ(countDelayMs(2), 0);
}

TEST_CASE(isp_chip_erase_rejects_invalid_poll_method) {
  Session s = isptest::preparedIsp();
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(
      s, 0x75, {CMD_CHIP_ERASE_ISP, 5, 2, 0xAC, 0x80, 0x00, 0x00});
  expectSimpleResponse(out, 0x75, CMD_CHIP_ERASE_ISP, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_CHIP_ERASE_ISP);
  CHECK(!hasHardwareActivity());
}

TEST_CASE(tpi_discharge_delay_applied_on_reset_toggles) {
  // Host sets PARAM_DISCHARGEDELAY=232 after TPI ENTER (avrdude behavior);
  // LEAVE toggles RESET high: assert the switched 510 ohm discharge sink for
  // 232 ms, release it, then drive RESET high.
  {
    Session s = fresh();
    FakeTpiTarget target;
    xprogtest::enterTpi(s, target, 0x10);
    std::vector<uint8_t> out = testutil::send(
        s, 0x12, {CMD_SET_PARAMETER, PARAM_DISCHARGEDELAY, 232});
    expectSimpleResponse(out, 0x12, CMD_SET_PARAMETER, STATUS_CMD_OK);
    CHECK_EQ((int)s.PARAM_DISCHARGEDELAY_VAL, 232);
    hosthal::clearEvents();
    const uint64_t t0 = hosthal::nowUs();
    out = testutil::send(s, 0x13, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
    const uint64_t elapsed = hosthal::nowUs() - t0;
    xprogtest::expectXprog(out, 0x13, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
    CHECK_EQ(countDelayMs(232), 1);
    CHECK_EQ(elapsed, (uint64_t)232000);
    const int onWrite = findDischargeWrite(true);
    const int onDdr = findDischargeDdr(true);
    const int d232 = findDelayMs(232);
    const int offWrite = findDischargeWrite(false, (size_t)(d232 + 1));
    const int offDdr = findDischargeDdr(false, (size_t)(d232 + 1));
    const int resetHigh = xprogtest::findPinWrite(XPROG_PIN_RESET, true);
    CHECK(onWrite >= 0);
    CHECK(onDdr >= 0);
    // Glitch-free assert: latch low, DDR output, then PORT high; delay;
    // latch low, DDR input (released), then drive RESET high.
    CHECK(onDdr < onWrite);
    CHECK(d232 > onWrite);
    CHECK(offWrite > d232);
    CHECK(offDdr > offWrite);
    CHECK(resetHigh > offDdr);
    // Sink control pin was released (input/low) after the sequence.
    CHECK_EQ((int)hosthal::ddrReg(DISCHARGE_PORT) & DISCHARGE_MASK, 0);
    CHECK_EQ((int)hosthal::portReg(DISCHARGE_PORT) & DISCHARGE_MASK, 0);
  }
  // Parameter preset before ENTER: both RESET toggles in TPI ENTER switch
  // the discharge sink on for 7 ms before driving the new RESET level.
  {
    Session s = fresh();
    FakeTpiTarget target;
    std::vector<uint8_t> out = testutil::send(
        s, 0x20, {CMD_XPROG_SETMODE, XPRG_MODE_TPI});
    expectSimpleResponse(out, 0x20, CMD_XPROG_SETMODE, STATUS_CMD_OK);
    out = testutil::send(
        s, 0x21, {CMD_SET_PARAMETER, PARAM_DISCHARGEDELAY, 7});
    expectSimpleResponse(out, 0x21, CMD_SET_PARAMETER, STATUS_CMD_OK);
    target.attach();
    // The sink control starts safe: input/low (frontendInit resets it on
    // bare; fresh fake HAL starts at zero input).
    CHECK_EQ((int)hosthal::ddrReg(DISCHARGE_PORT) & DISCHARGE_MASK, 0);
    CHECK_EQ((int)hosthal::portReg(DISCHARGE_PORT) & DISCHARGE_MASK, 0);
    hosthal::clearEvents();
    out = testutil::send(s, 0x22, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
    xprogtest::expectXprog(out, 0x22, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
    CHECK_EQ(countDelayMs(7), 2);
    CHECK_EQ(countDelayMs(150), 2);
    CHECK_EQ(countDelayMs(10), 1);
    // Two reset toggles -> two 7 ms discharge pulses (on/off each time).
    int onCount = 0, offCount = 0;
    for (const hosthal::Event& e : hosthal::events()) {
      if (e.type == hosthal::EventType::PortWrite && e.a == DISCHARGE_PORT) {
        if ((e.b & DISCHARGE_MASK) != 0) onCount++;
        else offCount++;
      }
    }
    // Each glitch-free assert starts with a low-latch write, so two pulses
    // produce two high writes and four low writes (2 pre-latch + 2 releases).
    CHECK_EQ(onCount, 2);
    CHECK_EQ(offCount, 4);
    CHECK_EQ((int)hosthal::ddrReg(DISCHARGE_PORT) & DISCHARGE_MASK, 0);
  }
  // PARAM_DISCHARGEDELAY=0 (default): no switched-sink assertion and no
  // inserted delay on TPI RESET toggles.
  {
    Session s = fresh();
    FakeTpiTarget target;
    hosthal::clearEvents();
    xprogtest::enterTpi(s, target, 0x30);
    int onCount = 0;
    for (const hosthal::Event& e : hosthal::events()) {
      if (e.type == hosthal::EventType::PortWrite && e.a == DISCHARGE_PORT &&
          (e.b & DISCHARGE_MASK) != 0) onCount++;
      CHECK(!(e.type == hosthal::EventType::DelayUs && e.a > 100));
    }
    CHECK_EQ(onCount, 0);
    CHECK_EQ(countDelayMs(150), 2);
    CHECK_EQ(countDelayMs(10), 1);
  }
}
