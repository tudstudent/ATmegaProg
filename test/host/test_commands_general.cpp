/*
  test_commands_general.cpp
  General STK500v2 commands and parameter compatibility tests:
  SIGN_ON, SET/GET_PARAMETER (1-byte and 2-byte params, validation, unknown
  statuses, vendor ScratchMonkey LED parameter), LOAD_ADDRESS validation,
  SET_CONTROL_STACK storage, XPROG_SETMODE and unknown XPROG handling.
*/

#include <cstring>
#include <vector>

#include "V2commands.h"
#include "app/version.h"
#include "config.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "hal/ui.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "test_runner.h"
#include "commands_test_utils.h"

using cmdtest::expectSimpleResponse;
using cmdtest::fresh;

namespace {

void expectGetByte(Session& s, uint8_t seq, uint8_t param, uint8_t value) {
  std::vector<uint8_t> out = testutil::send(s, seq, {CMD_GET_PARAMETER, param});
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)testutil::frameSeq(out), (int)seq);
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK, value}));
}

void expectGetTwoByte(Session& s, uint8_t seq, uint8_t param, uint16_t value) {
  std::vector<uint8_t> out = testutil::send(s, seq, {CMD_GET_PARAMETER, param});
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)testutil::frameSeq(out), (int)seq);
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK,
                                       (uint8_t)(value >> 8), (uint8_t)(value & 0xFF)}));
}

void expectFailed(Session& s, uint8_t seq, const std::vector<uint8_t>& body,
                  uint8_t cmd) {
  std::vector<uint8_t> out = testutil::send(s, seq, body);
  expectSimpleResponse(out, seq, cmd, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, (int)cmd);
}

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
// Returns the UiStatusLeds masks recorded since the last clearUiEvents().
std::vector<uint8_t> statusLedMasks() {
  std::vector<uint8_t> masks;
  for (const hosthal::UiEvent& e : hosthal::uiEvents()) {
    if (e.kind == hosthal::UiEvent::UiStatusLeds) masks.push_back((uint8_t)e.a);
  }
  return masks;
}
#endif

}  // namespace

TEST_CASE(general_sign_on_and_fixed_unknown_commands_unchanged) {
  Session s = fresh();
  std::vector<uint8_t> out = testutil::send(s, 0x21, {CMD_SIGN_ON});
  std::vector<uint8_t> expected = {
      MESSAGE_START, 0x21, 0x00, 0x0B, TOKEN, CMD_SIGN_ON, STATUS_CMD_OK,
      0x08, 'S', 'T', 'K', '5', '0', '0', '_', '2', 0x22};
  CHECK_BYTES_EQ(out, expected);

  expectSimpleResponse(testutil::send(s, 0x22, {CMD_SET_DEVICE_PARAMETERS, 0, 0}),
                       0x22, CMD_SET_DEVICE_PARAMETERS, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_SET_DEVICE_PARAMETERS);
  expectSimpleResponse(testutil::send(s, 0x23, {CMD_OSCCAL, 0}),
                       0x23, CMD_OSCCAL, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_OSCCAL);
  expectSimpleResponse(testutil::send(s, 0x24, {CMD_FIRMWARE_UPGRADE, 0}),
                       0x24, CMD_FIRMWARE_UPGRADE, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_FIRMWARE_UPGRADE);
}

TEST_CASE(general_get_parameter_defaults_and_readonly_stubs) {
  Session s = fresh();
  expectGetByte(s, 0x30, PARAM_BUILD_NUMBER_LOW, 16);
  expectGetByte(s, 0x31, PARAM_BUILD_NUMBER_HIGH, 1);
  expectGetByte(s, 0x32, PARAM_HW_VER, HWVERSION);
  expectGetByte(s, 0x33, PARAM_SW_MAJOR, SWMAJOR);
  expectGetByte(s, 0x34, PARAM_SW_MINOR, SWMINOR);
  expectGetByte(s, 0x35, PARAM_VTARGET, 50);
  expectGetByte(s, 0x36, PARAM_VADJUST, 50);
  expectGetByte(s, 0x37, PARAM_OSC_PSCALE, 1);
  expectGetByte(s, 0x38, PARAM_OSC_CMATCH, 80);
  expectGetByte(s, 0x39, PARAM_SCK_DURATION, 4);
  expectGetByte(s, 0x3A, PARAM_RESET_POLARITY, 1);
  expectGetByte(s, 0x3B, PARAM_CONTROLLER_INIT, 0);
  // Read-only STK500/STK600 stubs return 0 with STATUS_CMD_OK.
  expectGetByte(s, 0x3C, PARAM_TOPCARD_DETECT, 0);
  expectGetByte(s, 0x3D, PARAM_STATUS, 0);
  expectGetByte(s, 0x3E, PARAM_DATA, 0);
  expectGetByte(s, 0x3F, PARAM_STATUS_TGT_CONN, 0);
  // STK600 TPI / vendor write-only style parameters read back their latch.
  expectGetByte(s, 0x40, PARAM_DISCHARGEDELAY, 0);
  expectGetByte(s, 0x41, PARAM_SCRATCHMONKEY_STATUS_LEDS, 0);
  // 2-byte SCK duration: default 4 -> response body [03, 00, 00, 04].
  expectGetTwoByte(s, 0x42, PARAM2_SCK_DURATION, 4);
  CHECK_EQ((int)s.STKError, 0);
}

TEST_CASE(general_set_get_all_one_byte_parameters) {
  struct Entry {
    uint8_t param;
    uint8_t value;
  };
  const Entry table[] = {
      {PARAM_VTARGET, 45},        // permissive: stored even if not 50
      {PARAM_VADJUST, 48},
      {PARAM_OSC_PSCALE, 2},
      {PARAM_OSC_CMATCH, 70},
      {PARAM_SCK_DURATION, 9},
      {PARAM_RESET_POLARITY, 0},
      {PARAM_CONTROLLER_INIT, 5},
      {PARAM_DISCHARGEDELAY, 25},
  };
  Session s = fresh();
  uint8_t seq = 0x50;
  for (const Entry& e : table) {
    std::vector<uint8_t> out =
        testutil::send(s, seq, {CMD_SET_PARAMETER, e.param, e.value});
    expectSimpleResponse(out, seq, CMD_SET_PARAMETER, STATUS_CMD_OK);
    seq++;
    expectGetByte(s, seq++, e.param, e.value);
  }
  CHECK_EQ((int)s.PARAM_VTARGET_VAL, 45);
  CHECK_EQ((int)s.PARAM_VADJUST_VAL, 48);
  CHECK_EQ((int)s.PARAM_OSC_PSCALE_VAL, 2);
  CHECK_EQ((int)s.PARAM_OSC_CMATCH_VAL, 70);
  // Setting OSC_PSCALE/CMATCH live-starts/updates the hardware clock-out.
  CHECK_EQ(hosthal::clockOutActive(), true);
  CHECK_EQ((int)hosthal::clockOutPort(), (int)HAL_PORTB);
  CHECK_EQ((int)hosthal::clockOutMask(), 0x80);
  // Raw OSC bytes 2/70 are converted to the 16 MHz Timer1 divider that
  // approximates AVR068 STK500 fsys=7.3728 MHz: ps=1, n=1233 (cmatch 1232).
  CHECK_EQ((int)hosthal::clockOutPscale(), 1);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 1232);
  CHECK_EQ((int)s.PARAM_SCK_DURATION_VAL, 9);
  CHECK_EQ((int)s.PARAM_RESET_POLARITY_VAL, 0);
  CHECK_EQ((int)s.PARAM_CONTROLLER_INIT_VAL, 5);
  CHECK_EQ((int)s.PARAM_DISCHARGEDELAY_VAL, 25);

  // VTARGET is permissive: another non-50 value is accepted and stored.
  const uint8_t setSeq = seq++;
  expectSimpleResponse(
      testutil::send(s, setSeq, {CMD_SET_PARAMETER, PARAM_VTARGET, 33}),
      setSeq, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ((int)s.PARAM_VTARGET_VAL, 33);
  expectGetByte(s, seq++, PARAM_VTARGET, 33);
}

TEST_CASE(general_sck_duration_one_and_two_byte_parameters) {
  Session s = fresh();
  CHECK_EQ((int)s.PARAM_SCK_DURATION_VAL, 4);
  expectGetByte(s, 0x60, PARAM_SCK_DURATION, 4);
  expectGetTwoByte(s, 0x61, PARAM2_SCK_DURATION, 0x0004);

  // 1-byte SET updates the whole uint16 value (0..255).
  expectSimpleResponse(testutil::send(s, 0x62, {CMD_SET_PARAMETER, PARAM_SCK_DURATION, 7}),
                       0x62, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ((int)s.PARAM_SCK_DURATION_VAL, 7);
  expectGetByte(s, 0x63, PARAM_SCK_DURATION, 7);
  expectGetTwoByte(s, 0x64, PARAM2_SCK_DURATION, 0x0007);

  // 2-byte SET (PARAM2_SCK_DURATION): big-endian hi, lo, valid 0..4095.
  expectSimpleResponse(
      testutil::send(s, 0x65, {CMD_SET_PARAMETER, PARAM2_SCK_DURATION, 0x0F, 0xFF}),
      0x65, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ((int)s.PARAM_SCK_DURATION_VAL, 0x0FFF);
  expectGetByte(s, 0x66, PARAM_SCK_DURATION, 0xFF);       // low byte
  expectGetTwoByte(s, 0x67, PARAM2_SCK_DURATION, 0x0FFF); // full 16-bit

  expectSimpleResponse(
      testutil::send(s, 0x68, {CMD_SET_PARAMETER, PARAM2_SCK_DURATION, 0x0A, 0xBC}),
      0x68, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ((int)s.PARAM_SCK_DURATION_VAL, 0x0ABC);
  expectGetTwoByte(s, 0x69, PARAM2_SCK_DURATION, 0x0ABC);
  expectGetByte(s, 0x6A, PARAM_SCK_DURATION, 0xBC);

  // A following 1-byte SET replaces the 16-bit value (zero-extended).
  expectSimpleResponse(testutil::send(s, 0x6B, {CMD_SET_PARAMETER, PARAM_SCK_DURATION, 3}),
                       0x6B, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ((int)s.PARAM_SCK_DURATION_VAL, 3);
  expectGetTwoByte(s, 0x6C, PARAM2_SCK_DURATION, 0x0003);

  // AVR068 1-byte max is 254 (255 rejected); AVR079 2-byte max is 4095
  // (4096 and 0xFFFF rejected); rejected SETs leave the value unchanged.
  expectFailed(s, 0x6D, {CMD_SET_PARAMETER, PARAM_SCK_DURATION, 255},
               CMD_SET_PARAMETER);
  CHECK_EQ((int)s.PARAM_SCK_DURATION_VAL, 3);
  expectSimpleResponse(testutil::send(s, 0x6E, {CMD_SET_PARAMETER, PARAM_SCK_DURATION, 254}),
                       0x6E, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ((int)s.PARAM_SCK_DURATION_VAL, 254);
  expectFailed(s, 0x6F, {CMD_SET_PARAMETER, PARAM2_SCK_DURATION, 0x10, 0x00},
               CMD_SET_PARAMETER);
  expectFailed(s, 0x70, {CMD_SET_PARAMETER, PARAM2_SCK_DURATION, 0xFF, 0xFF},
               CMD_SET_PARAMETER);
  CHECK_EQ((int)s.PARAM_SCK_DURATION_VAL, 254);
  expectSimpleResponse(
      testutil::send(s, 0x71, {CMD_SET_PARAMETER, PARAM2_SCK_DURATION, 0x0F, 0xFF}),
      0x71, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ((int)s.PARAM_SCK_DURATION_VAL, 0x0FFF);
}

TEST_CASE(general_set_parameter_unknown_and_malformed) {
  Session s = fresh();
  CHECK_EQ(hosthal::clockOutActive(), false);
  CHECK_EQ(hosthal::clockOutStartCount(), 0);
  CHECK_EQ(hosthal::clockOutStopCount(), 0);
  // Prime values so stale-buffer reads would be detectable.
  CHECK(testutil::send(s, 0x70, {CMD_SET_PARAMETER, PARAM_VTARGET, 45}).size() > 0);
  CHECK(testutil::send(s, 0x71, {CMD_SET_PARAMETER, PARAM2_SCK_DURATION, 0x0A, 0xBC}).size() > 0);

  // Unknown 1-byte and 2-byte parameter IDs -> STATUS_CMD_FAILED (0xC0).
  expectFailed(s, 0x72, {CMD_SET_PARAMETER, 0x77, 0x12}, CMD_SET_PARAMETER);
  expectFailed(s, 0x73, {CMD_SET_PARAMETER, 0xCF, 0x12, 0x34}, CMD_SET_PARAMETER);

  // Truncated bodies: validation happens before reading value bytes.
  expectFailed(s, 0x74, {CMD_SET_PARAMETER}, CMD_SET_PARAMETER);
  expectFailed(s, 0x75, {CMD_SET_PARAMETER, PARAM_VTARGET}, CMD_SET_PARAMETER);
  expectFailed(s, 0x76, {CMD_SET_PARAMETER, PARAM2_SCK_DURATION, 0x56}, CMD_SET_PARAMETER);
  expectFailed(s, 0x77, {CMD_SET_PARAMETER, 0xCF, 0x56}, CMD_SET_PARAMETER);  // unknown 2-byte, truncated
  expectFailed(s, 0x79, {CMD_SET_PARAMETER, PARAM_OSC_PSCALE}, CMD_SET_PARAMETER);
  expectFailed(s, 0x7A, {CMD_SET_PARAMETER, PARAM_OSC_CMATCH}, CMD_SET_PARAMETER);
  CHECK_EQ((int)s.PARAM_VTARGET_VAL, 45);            // untouched by malformed/unknown SET
  CHECK_EQ((int)s.PARAM_SCK_DURATION_VAL, 0x0ABC);   // no partial 2-byte write
  // Malformed oscillator SETs never start or stop the clock.
  CHECK_EQ(hosthal::clockOutActive(), false);
  CHECK_EQ(hosthal::clockOutStartCount(), 0);
  CHECK_EQ(hosthal::clockOutStopCount(), 0);
  CHECK_EQ((int)s.PARAM_OSC_PSCALE_VAL, 1);
  CHECK_EQ((int)s.PARAM_OSC_CMATCH_VAL, 80);

  // Session still works after malformed frames.
  expectSimpleResponse(testutil::send(s, 0x78, {CMD_SET_PARAMETER, PARAM_VTARGET, 40}),
                       0x78, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ((int)s.PARAM_VTARGET_VAL, 40);
}

TEST_CASE(general_oscillator_parameters_control_clock_output) {
  frontendClockOutSet(0, 80);  // release static frontend state from earlier tests
  Session s = fresh();
  CHECK_EQ(hosthal::clockOutActive(), false);
  CHECK_EQ(hosthal::clockOutStartCount(), 0);
  CHECK_EQ(hosthal::clockOutStopCount(), 0);

  // SET PSCALE=3 activates immediately with the default cmatch 80.
  expectSimpleResponse(
      testutil::send(s, 0xD0, {CMD_SET_PARAMETER, PARAM_OSC_PSCALE, 3}),
      0xD0, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ((int)s.PARAM_OSC_PSCALE_VAL, 3);
  CHECK_EQ((int)s.PARAM_OSC_CMATCH_VAL, 80);
  CHECK_EQ(hosthal::clockOutActive(), true);
  CHECK_EQ((int)hosthal::clockOutPort(), (int)HAL_PORTB);
  CHECK_EQ((int)hosthal::clockOutMask(), 0x80);
  // AVR068 STK500 parser: ps=3 (/32), cmatch=80 -> target divider
  // 32*81*625/288 = 5625; Timer1 /1 OCR 5624.
  CHECK_EQ((int)hosthal::clockOutPscale(), 1);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 5624);
  CHECK_EQ(hosthal::clockOutStartCount(), 1);
  CHECK_EQ(hosthal::clockOutStopCount(), 0);

  // SET CMATCH=200 updates the running clock live.
  expectSimpleResponse(
      testutil::send(s, 0xD1, {CMD_SET_PARAMETER, PARAM_OSC_CMATCH, 200}),
      0xD1, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ((int)s.PARAM_OSC_CMATCH_VAL, 200);
  CHECK_EQ(hosthal::clockOutActive(), true);
  CHECK_EQ((int)hosthal::clockOutPscale(), 1);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 13957);
  CHECK_EQ(hosthal::clockOutStartCount(), 2);
  expectGetByte(s, 0xD2, PARAM_OSC_PSCALE, 3);
  expectGetByte(s, 0xD3, PARAM_OSC_CMATCH, 200);

  // Raw pscale > 7 is stored/read back raw (0x0B = 11) but hardware masks &7.
  expectSimpleResponse(
      testutil::send(s, 0xD4, {CMD_SET_PARAMETER, PARAM_OSC_PSCALE, 0x0B}),
      0xD4, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ((int)s.PARAM_OSC_PSCALE_VAL, 0x0B);
  expectGetByte(s, 0xD5, PARAM_OSC_PSCALE, 0x0B);
  CHECK_EQ(hosthal::clockOutActive(), true);
  CHECK_EQ((int)hosthal::clockOutPscale(), 1);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 13957);

  // SET PSCALE=0 stops and releases the clock-out pin.
  expectSimpleResponse(
      testutil::send(s, 0xD6, {CMD_SET_PARAMETER, PARAM_OSC_PSCALE, 0}),
      0xD6, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ((int)s.PARAM_OSC_PSCALE_VAL, 0);
  expectGetByte(s, 0xD7, PARAM_OSC_PSCALE, 0);
  CHECK_EQ(hosthal::clockOutActive(), false);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB) & 0x80, 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB) & 0x80, 0);
  CHECK_EQ(hosthal::clockOutStopCount(), 1);

  // SET CMATCH alone while pscale is 0 stores the value without restarting.
  const int startsBefore = hosthal::clockOutStartCount();
  expectSimpleResponse(
      testutil::send(s, 0xD8, {CMD_SET_PARAMETER, PARAM_OSC_CMATCH, 50}),
      0xD8, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ((int)s.PARAM_OSC_CMATCH_VAL, 50);
  expectGetByte(s, 0xD9, PARAM_OSC_CMATCH, 50);
  CHECK_EQ(hosthal::clockOutActive(), false);
  CHECK_EQ(hosthal::clockOutStartCount(), startsBefore);

  // CMATCH=0 then PSCALE=1 starts the clock with 1/0.
  expectSimpleResponse(
      testutil::send(s, 0xDA, {CMD_SET_PARAMETER, PARAM_OSC_CMATCH, 0}),
      0xDA, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ(hosthal::clockOutActive(), false);
  expectSimpleResponse(
      testutil::send(s, 0xDB, {CMD_SET_PARAMETER, PARAM_OSC_PSCALE, 1}),
      0xDB, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ(hosthal::clockOutActive(), true);
  CHECK_EQ((int)hosthal::clockOutPscale(), 1);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 1);
  CHECK_EQ((int)hosthal::clockOutPort(), (int)HAL_PORTB);
  CHECK_EQ((int)hosthal::clockOutMask(), 0x80);
  expectGetByte(s, 0xDC, PARAM_OSC_PSCALE, 1);
  expectGetByte(s, 0xDD, PARAM_OSC_CMATCH, 0);

  // Raw pscale 8 masks to effective 0 and stops/releases too.
  expectSimpleResponse(
      testutil::send(s, 0xDE, {CMD_SET_PARAMETER, PARAM_OSC_PSCALE, 8}),
      0xDE, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ((int)s.PARAM_OSC_PSCALE_VAL, 8);
  CHECK_EQ(hosthal::clockOutActive(), false);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB) & 0x80, 0);
  expectGetByte(s, 0xDF, PARAM_OSC_PSCALE, 8);
}

TEST_CASE(general_avr068_clock_matches_stk500_7m3728_frequency) {
  // AVR068 / avrdude stk500v2 STK500_2 oscillator (my.xtal = 7,372,800 Hz):
  // f_avr068 = 7372800 / (ps * (cmatch + 1) * 2). The firmware converts the
  // raw host bytes to the closest ATmega2560 Timer1 divider at F_CPU=16 MHz;
  // verify the timer-derived hardware frequency tracks the published value.
  frontendClockOutSet(0, 0);
  Session s = fresh();
  const uint16_t prescalers[7] = {1, 8, 32, 64, 128, 256, 1024};
  const uint16_t hwMap[8] = {0, 1, 8, 32, 64, 128, 256, 1024};
  struct Case {
    uint8_t ps;
    uint8_t cmatch;
  };
  const Case cases[] = {{1, 80}, {2, 70}, {3, 80}, {3, 200},
                        {4, 120}, {5, 50}, {6, 200}, {7, 255}};
  uint8_t seq = 0x10;
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
    const Case& c = cases[i];
    const uint8_t psSeq = seq++;
    expectSimpleResponse(
        testutil::send(s, psSeq, {CMD_SET_PARAMETER, PARAM_OSC_PSCALE, c.ps}),
        psSeq, CMD_SET_PARAMETER, STATUS_CMD_OK);
    const uint8_t cmSeq = seq++;
    expectSimpleResponse(
        testutil::send(s, cmSeq, {CMD_SET_PARAMETER, PARAM_OSC_CMATCH,
                                  c.cmatch}),
        cmSeq, CMD_SET_PARAMETER, STATUS_CMD_OK);
    CHECK_EQ((int)s.PARAM_OSC_PSCALE_VAL, (int)c.ps);
    CHECK_EQ((int)s.PARAM_OSC_CMATCH_VAL, (int)c.cmatch);
    CHECK(hosthal::clockOutActive());
    const uint16_t hwPs = hwMap[hosthal::clockOutPscale() & 7];
    const uint32_t hwN = (uint32_t)hosthal::clockOutCmatch() + 1UL;
    CHECK(hwPs != 0);
    const double fHw = 16000000.0 / (2.0 * hwPs * hwN);
    // avrdude stk500v2_fosc_value() formula for STK500_2.
    const double fAvr = 7372800.0 /
                        (2.0 * prescalers[c.ps - 1] * (c.cmatch + 1.0));
    const double err = (fHw - fAvr) / fAvr;
    CHECK(err > -0.01 && err < 0.01);
    // Default 1/80 (avrdude reports ~45.5 kHz, not 98.77 kHz).
    if (c.ps == 1 && c.cmatch == 80) {
      CHECK(fHw > 45400.0 && fHw < 45650.0);
      CHECK(fAvr > 45400.0 && fAvr < 45650.0);
    }
  }
  frontendClockOutSet(0, 80);
}

TEST_CASE(general_get_parameter_unknown_and_malformed) {
  Session s = fresh();
  std::vector<uint8_t> out =
      testutil::send(s, 0x80, {CMD_GET_PARAMETER, 0x77});
  expectSimpleResponse(out, 0x80, CMD_GET_PARAMETER, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_GET_PARAMETER);

  out = testutil::send(s, 0x81, {CMD_GET_PARAMETER, 0xCF});  // unknown 2-byte ID
  expectSimpleResponse(out, 0x81, CMD_GET_PARAMETER, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_GET_PARAMETER);

  out = testutil::send(s, 0x82, {CMD_GET_PARAMETER});  // missing param byte
  expectSimpleResponse(out, 0x82, CMD_GET_PARAMETER, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_GET_PARAMETER);

  expectGetByte(s, 0x83, PARAM_SW_MINOR, 10);
}

TEST_CASE(general_scratchmonkey_status_leds_hook) {
  Session s = fresh();
  CHECK_EQ((int)s.statusLedMask, 0);
  CHECK_EQ(g_frontendCaps.hasUi ? 1 : 0,
           ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD ? 1 : 0);

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  const uint8_t masks[] = {SCRATCHMONKEY_RDY_LED | SCRATCHMONKEY_PGM_LED, 0x0F,
                           SCRATCHMONKEY_VFY_LED, SCRATCHMONKEY_ERR_LED, 0x00};
  uint8_t seq = 0x90;
  for (uint8_t mask : masks) {
    hosthal::clearUiEvents();
    std::vector<uint8_t> out = testutil::send(
        s, seq, {CMD_SET_PARAMETER, PARAM_SCRATCHMONKEY_STATUS_LEDS, mask});
    expectSimpleResponse(out, seq, CMD_SET_PARAMETER, STATUS_CMD_OK);
    CHECK_EQ((int)s.statusLedMask, (int)mask);
    std::vector<uint8_t> calls = statusLedMasks();
    CHECK_EQ((size_t)calls.size(), (size_t)1);
    if (calls.size() == 1) CHECK_EQ((int)calls[0], (int)mask);
    seq++;
    expectGetByte(s, seq++, PARAM_SCRATCHMONKEY_STATUS_LEDS, mask);
  }
#else
  // Bare fixture: UI hook is the inline no-op stub, no UI events are recorded,
  // the parameter still stores/reads back and returns OK.
  hosthal::clearUiEvents();
  std::vector<uint8_t> out = testutil::send(
      s, 0x90, {CMD_SET_PARAMETER, PARAM_SCRATCHMONKEY_STATUS_LEDS, 0x0F});
  expectSimpleResponse(out, 0x90, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ((int)s.statusLedMask, 0x0F);
  CHECK(hosthal::uiEvents().empty());
  expectGetByte(s, 0x91, PARAM_SCRATCHMONKEY_STATUS_LEDS, 0x0F);
#endif
}

TEST_CASE(general_load_address_validation) {
  Session s = fresh();
  std::vector<uint8_t> out =
      testutil::send(s, 0x98, {CMD_LOAD_ADDRESS, 0x12, 0x34, 0x56, 0x78});
  expectSimpleResponse(out, 0x98, CMD_LOAD_ADDRESS, STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0x12345678);

  // Too short or too long: rejected BEFORE reading bytes; address unchanged.
  expectFailed(s, 0x99, {CMD_LOAD_ADDRESS}, CMD_LOAD_ADDRESS);
  expectFailed(s, 0x9A, {CMD_LOAD_ADDRESS, 0x01}, CMD_LOAD_ADDRESS);
  expectFailed(s, 0x9B, {CMD_LOAD_ADDRESS, 0x01, 0x02}, CMD_LOAD_ADDRESS);
  expectFailed(s, 0x9C, {CMD_LOAD_ADDRESS, 0x01, 0x02, 0x03}, CMD_LOAD_ADDRESS);
  expectFailed(s, 0x9D, {CMD_LOAD_ADDRESS, 0x01, 0x02, 0x03, 0x04, 0x05}, CMD_LOAD_ADDRESS);
  CHECK_EQ(s.STKP_address, (uint32_t)0x12345678);

  out = testutil::send(s, 0x9E, {CMD_LOAD_ADDRESS, 0xDE, 0xAD, 0xBE, 0xEF});
  expectSimpleResponse(out, 0x9E, CMD_LOAD_ADDRESS, STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0xDEADBEEF);
}

TEST_CASE(general_set_control_stack_storage) {
  Session s = fresh();
  CHECK_EQ(s.controlStackLoaded, false);
  for (int i = 0; i < 32; i++) CHECK_EQ((int)s.controlStack[i], 0);

  // Malformed lengths: cmd only, 31 data bytes, 33 data bytes -> FAILED.
  expectFailed(s, 0xA0, {CMD_SET_CONTROL_STACK}, CMD_SET_CONTROL_STACK);
  std::vector<uint8_t> shortBody = {CMD_SET_CONTROL_STACK};
  for (int i = 0; i < 31; i++) shortBody.push_back((uint8_t)(0x10 + i));
  expectFailed(s, 0xA1, shortBody, CMD_SET_CONTROL_STACK);
  std::vector<uint8_t> longBody = {CMD_SET_CONTROL_STACK};
  for (int i = 0; i < 33; i++) longBody.push_back((uint8_t)(0x20 + i));
  expectFailed(s, 0xA2, longBody, CMD_SET_CONTROL_STACK);
  CHECK_EQ(s.controlStackLoaded, false);
  for (int i = 0; i < 32; i++) CHECK_EQ((int)s.controlStack[i], 0);

  // Valid 33-byte body: cmd + 32 stack bytes incl. 0x00/0xFF at boundaries.
  std::vector<uint8_t> body = {CMD_SET_CONTROL_STACK};
  std::vector<uint8_t> pattern(32);
  for (int i = 0; i < 32; i++) {
    uint8_t b = (uint8_t)(i * 7 + 3);
    if (i == 0) b = 0x00;
    if (i == 1) b = 0xFF;
    if (i == 31) b = 0xFE;
    pattern[i] = b;
    body.push_back(b);
  }
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(s, 0xA3, body);
  expectSimpleResponse(out, 0xA3, CMD_SET_CONTROL_STACK, STATUS_CMD_OK);
  CHECK_EQ(s.controlStackLoaded, true);
  CHECK(!cmdtest::hasHardwareActivity());  // stored only, no pin activity
  for (int i = 0; i < 32; i++) CHECK_EQ((int)s.controlStack[i], (int)pattern[i]);

  // A second valid stack overwrites all 32 positions.
  std::vector<uint8_t> body2 = {CMD_SET_CONTROL_STACK};
  for (int i = 0; i < 32; i++) body2.push_back((uint8_t)(0xFF - i));
  out = testutil::send(s, 0xA4, body2);
  expectSimpleResponse(out, 0xA4, CMD_SET_CONTROL_STACK, STATUS_CMD_OK);
  CHECK_EQ(s.controlStackLoaded, true);
  for (int i = 0; i < 32; i++) CHECK_EQ((int)s.controlStack[i], 0xFF - i);

  // Malformed frame after a valid one must not disturb the stored stack.
  expectFailed(s, 0xA5, shortBody, CMD_SET_CONTROL_STACK);
  CHECK_EQ(s.controlStackLoaded, true);
  for (int i = 0; i < 32; i++) CHECK_EQ((int)s.controlStack[i], 0xFF - i);
  // HVPP engine still uses fixed pins in this branch (no control-stack use).
  CHECK_EQ((int)s.HVPP.PAGEL, 0);
}

TEST_CASE(general_xprog_setmode_and_xprog_wrapper) {
  Session s = fresh();
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_PDI);

  // CMD_XPROG (0x50) unknown subcmd -> XPROG response [0x50, subcmd, FAILED].
  std::vector<uint8_t> out = testutil::send(s, 0xB0, {0x50, 0x7F});
  CHECK(testutil::frameIsValid(out));
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{0x50, 0x7F, XPRG_ERR_FAILED}));
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_PDI);

  // SETMODE accepts PDI (0) and TPI (2); extra trailing bytes ignored.
  expectSimpleResponse(testutil::send(s, 0xB1, {CMD_XPROG_SETMODE, XPRG_MODE_TPI}),
                       0xB1, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_TPI);
  expectSimpleResponse(
      testutil::send(s, 0xB2, {CMD_XPROG_SETMODE, XPRG_MODE_PDI, 0xAA}),
      0xB2, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_PDI);

  // JTAG (1) is accepted and can be switched back to PDI.
  out = testutil::send(s, 0xB3, {CMD_XPROG_SETMODE, XPRG_MODE_JTAG});
  expectSimpleResponse(out, 0xB3, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_JTAG);
  out = testutil::send(s, 0xB7, {CMD_XPROG_SETMODE, XPRG_MODE_PDI});
  expectSimpleResponse(out, 0xB7, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_PDI);

  // Unknown modes and missing mode are rejected; mode unchanged.
  out = testutil::send(s, 0xB4, {CMD_XPROG_SETMODE, 0xFF, 0xAA});
  expectSimpleResponse(out, 0xB4, CMD_XPROG_SETMODE, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_XPROG_SETMODE);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_PDI);
  out = testutil::send(s, 0xB5, {CMD_XPROG_SETMODE});
  expectSimpleResponse(out, 0xB5, CMD_XPROG_SETMODE, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_XPROG_SETMODE);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_PDI);

  // PDI mode (default): commands before ENTER are gated; the PDI engine
  // itself is covered by the PDI PHY/NVM host test suites.
  out = testutil::send(s, 0xB6, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  CHECK(testutil::frameIsValid(out));
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{0x50, XPRG_CMD_LEAVE_PROGMODE,
                                       XPRG_ERR_FAILED}));
}

TEST_CASE(general_malformed_commands_do_not_trace_stale_param) {
  Session s = fresh();
  s.STKdump = true;
  s.newClear = true;
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  hosthal::clearUiEvents();
  std::vector<uint8_t> out = testutil::send(s, 0xC0, {CMD_SET_PARAMETER});
  expectSimpleResponse(out, 0xC0, CMD_SET_PARAMETER, STATUS_CMD_FAILED);
  bool sawParamTrace = false;
  for (const hosthal::UiEvent& e : hosthal::uiEvents()) {
    if (e.kind == hosthal::UiEvent::UiTraceParam) sawParamTrace = true;
  }
  CHECK(!sawParamTrace);  // no param byte exists, stale msgBuffer[1] not traced

  hosthal::clearUiEvents();
  out = testutil::send(s, 0xC1, {CMD_GET_PARAMETER, PARAM_SW_MINOR});
  CHECK(testutil::frameIsValid(out));
  bool sawParam = false;
  for (const hosthal::UiEvent& e : hosthal::uiEvents()) {
    if (e.kind == hosthal::UiEvent::UiTraceParam) {
      sawParam = true;
      CHECK_EQ((int)e.a, (int)PARAM_SW_MINOR);
    }
  }
  CHECK(sawParam);
#else
  std::vector<uint8_t> out = testutil::send(s, 0xC0, {CMD_SET_PARAMETER});
  expectSimpleResponse(out, 0xC0, CMD_SET_PARAMETER, STATUS_CMD_FAILED);
  CHECK(hosthal::uiEvents().empty());
#endif
}
