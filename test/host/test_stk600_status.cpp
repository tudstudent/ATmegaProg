/*
  test_stk600_status.cpp
  STK600/STK500 status, board-management and analog/clock parameter
  emulation on both frontends:
    - PARAM_STATUS, PARAM_STATUS_TGT_CONN, CMD_CHECK_TARGET_CONNECTION
      (shield VTG_PIN ADC sense; bare documented PARAM_VTARGET emulation)
    - PARAM_TOPCARD_DETECT, virtual PARAM_ROUTINGCARD_ID / SOCKETCARD_ID /
      EXPCARD_ID card IDs derived from the active package profile,
      PARAM_BOARD_ID_STATUS, periphery version params
    - PARAM2_RC_ID_TABLE_REV / EC_ID_TABLE_REV + table-load command
      validation, PARAM2_AREF0/AREF1 validation/roundtrip,
      PARAM2_CLOCK_CONF OCT/DAC -> Timer1 clock-out mapping, PARAM_RESET.
*/

#include <vector>

#include "V2commands.h"
#include "app/version.h"
#include "config.h"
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

void expectGetByte(Session& s, uint8_t seq, uint8_t param, uint8_t value) {
  std::vector<uint8_t> out =
      testutil::send(s, seq, {CMD_GET_PARAMETER, param});
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)testutil::frameSeq(out), (int)seq);
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK, value}));
}

void expectGetTwoByte(Session& s, uint8_t seq, uint8_t param, uint16_t value) {
  std::vector<uint8_t> out =
      testutil::send(s, seq, {CMD_GET_PARAMETER, param});
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)testutil::frameSeq(out), (int)seq);
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK,
                                       (uint8_t)(value >> 8),
                                       (uint8_t)(value & 0xFF)}));
}

void setByte(Session& s, uint8_t seq, uint8_t param, uint8_t value) {
  std::vector<uint8_t> out =
      testutil::send(s, seq, {CMD_SET_PARAMETER, param, value});
  expectSimpleResponse(out, seq, CMD_SET_PARAMETER, STATUS_CMD_OK);
}

void setTwo(Session& s, uint8_t seq, uint8_t param, uint16_t value) {
  std::vector<uint8_t> out = testutil::send(
      s, seq, {CMD_SET_PARAMETER, param, (uint8_t)(value >> 8),
               (uint8_t)(value & 0xFF)});
  expectSimpleResponse(out, seq, CMD_SET_PARAMETER, STATUS_CMD_OK);
}

}  // namespace

TEST_CASE(stk600_virtual_cards_versions_and_table_load) {
  Session s = fresh();
  expectGetByte(s, 0x10, PARAM_TOPCARD_DETECT, 0x00);  // no STK500 topcard
  expectGetByte(s, 0x11, PARAM_ROUTINGCARD_ID, 0xFF);  // package 0 = absent
  expectGetByte(s, 0x12, PARAM_SOCKETCARD_ID, 0xFF);
  expectGetByte(s, 0x13, PARAM_EXPCARD_ID, 0xFF);
  expectGetByte(s, 0x14, PARAM_BOARD_ID_STATUS, 0x00);
  // Virtual periphery firmware versions mirror the master firmware version.
  expectGetByte(s, 0x15, PARAM_SW_MAJOR_PERIPHERY1, SWMAJOR);
  expectGetByte(s, 0x16, PARAM_SW_MINOR_PERIPHERY1, SWMINOR);
  expectGetByte(s, 0x17, PARAM_SW_MAJOR_PERIPHERY2, SWMAJOR);
  expectGetByte(s, 0x18, PARAM_SW_MINOR_PERIPHERY2, SWMINOR);
  expectGetTwoByte(s, 0x19, PARAM2_RC_ID_TABLE_REV, 1);
  expectGetTwoByte(s, 0x1A, PARAM2_EC_ID_TABLE_REV, 1);

  struct CardCase {
    uint8_t pkg;
    uint8_t rc;
    uint8_t sc;
  };
  const CardCase cases[] = {
      {1, 0x0D, 0xF1},   // 28-pin -> RC028M-6 + STK600-DIP socket
      {2, 0x08, 0xF1},   // 20-pin
      {3, 0x08, 0xF1},
      {4, 0x1C, 0xF1},   // 14-pin
      {5, 0x0C, 0xF1},   // 8-pin
      {6, 0x05, 0xF1},   // 40-pin
      {7, 0x05, 0xF1},
      {9, 0x1C, 0xF1},
      {10, 0x05, 0xF1},  // bare fixed-signal HVPP fixture package
      {12, 0x05, 0xF1},  // bare HVSP packages
      {13, 0x05, 0xF1},
      {0, 0xFF, 0xFF},   // no package / direct header
      {8, 0x0C, 0xF1},   // 8-pin TPI profile
      {11, 0x05, 0xF1},  // XPROG adapter profile (size 40)
  };
  uint8_t seq = 0x20;
  for (const CardCase& c : cases) {
    s.currentMCUpackage = c.pkg;
    expectGetByte(s, seq++, PARAM_ROUTINGCARD_ID, c.rc);
    expectGetByte(s, seq++, PARAM_SOCKETCARD_ID, c.sc);
    expectGetByte(s, seq++, PARAM_EXPCARD_ID, 0xFF);
    expectGetByte(s, seq++, PARAM_BOARD_ID_STATUS, 0x00);
  }

  // CMD_LOAD_RC_ID_TABLE: [0x0E, num_hi, num_lo, rev_hi, rev_lo, rows(3)].
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(
      s, 0x60,
      {CMD_LOAD_RC_ID_TABLE, 0x00, 0x05, 0x12, 0x34, 0x0D, 0xF1, 0x37});
  expectSimpleResponse(out, 0x60, CMD_LOAD_RC_ID_TABLE, STATUS_CMD_OK);
  CHECK(!cmdtest::hasHardwareActivity());
  expectGetTwoByte(s, 0x61, PARAM2_RC_ID_TABLE_REV, 0x1234);
  // Malformed RC table: wrong count/length/row size rejected, unchanged.
  const std::vector<std::vector<uint8_t> > badRc = {
      {CMD_LOAD_RC_ID_TABLE},
      {CMD_LOAD_RC_ID_TABLE, 0x00, 0x05, 0x12, 0x34, 0x0D, 0xF1},
      {CMD_LOAD_RC_ID_TABLE, 0x00, 0x04, 0x12, 0x34, 0x0D, 0xF1},
      {CMD_LOAD_RC_ID_TABLE, 0x00, 0x01, 0x12, 0x34},
  };
  seq = 0x62;
  for (const std::vector<uint8_t>& b : badRc) {
    out = testutil::send(s, seq, b);
    expectSimpleResponse(out, seq, CMD_LOAD_RC_ID_TABLE, STATUS_CMD_FAILED);
    seq++;
  }
  expectGetTwoByte(s, 0x67, PARAM2_RC_ID_TABLE_REV, 0x1234);

  // CMD_LOAD_EC_ID_TABLE: [0x0F, num_hi, num_lo, rev_hi, rev_lo, rows(2)].
  out = testutil::send(
      s, 0x68,
      {CMD_LOAD_EC_ID_TABLE, 0x00, 0x04, 0x00, 0x42, 0xF1, 0x37});
  expectSimpleResponse(out, 0x68, CMD_LOAD_EC_ID_TABLE, STATUS_CMD_OK);
  expectGetTwoByte(s, 0x69, PARAM2_EC_ID_TABLE_REV, 0x0042);
  out = testutil::send(
      s, 0x6A,
      {CMD_LOAD_EC_ID_TABLE, 0x00, 0x05, 0x00, 0x42, 0xF1, 0x37, 0x00});
  expectSimpleResponse(out, 0x6A, CMD_LOAD_EC_ID_TABLE, STATUS_CMD_FAILED);
  expectGetTwoByte(s, 0x6B, PARAM2_EC_ID_TABLE_REV, 0x0042);
}

TEST_CASE(stk600_status_target_connection_and_vtarget) {
  Session s = fresh();
  // Fresh fake HAL defaults the VTG_PIN ADC to 1023 (5.1 V on shield) and
  // PARAM_VTARGET defaults 50 (5.0 V emulated on bare): target powered.
  expectGetByte(s, 0x70, PARAM_STATUS_TGT_CONN, 0x00);  // STATUS_ISP_READY
  expectGetByte(s, 0x71, PARAM_STATUS, 0x00);
  std::vector<uint8_t> out = testutil::send(
      s, 0x72, {CMD_CHECK_TARGET_CONNECTION});
  CHECK(testutil::frameIsValid(out));
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_CHECK_TARGET_CONNECTION, 0x00,
                                       STATUS_CMD_OK}));
  // Malformed CMD_CHECK_TARGET_CONNECTION rejected.
  out = testutil::send(s, 0x73, {CMD_CHECK_TARGET_CONNECTION, 0x00});
  expectSimpleResponse(out, 0x73, CMD_CHECK_TARGET_CONNECTION,
                       STATUS_CMD_FAILED);

  // Active programming mode sets STATUS_PROGMODE (bit 6).
  s.progMode = STK_PROGMODE_ISP;
  expectGetByte(s, 0x74, PARAM_STATUS, 0x40);
  s.progMode = STK_PROGMODE_NONE;

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  // Shield VTG_PIN ADC sense: 0 V -> target not detected (0x10) and
  // VTG_ERROR bit 4 when a nonzero VTARGET is expected.
  hosthal::setAnalogValue(VTG_PIN, 0);
  expectGetByte(s, 0x75, PARAM_STATUS_TGT_CONN, 0x10);
  expectGetByte(s, 0x76, PARAM_STATUS, 0x10);
  out = testutil::send(s, 0x77, {CMD_CHECK_TARGET_CONNECTION});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_CHECK_TARGET_CONNECTION, 0x10,
                                       STATUS_CMD_OK}));
  setByte(s, 0x78, PARAM_VTARGET, 0);
  expectGetByte(s, 0x79, PARAM_STATUS, 0x00);  // hosting 0 V: no VTG error
  expectGetByte(s, 0x7A, PARAM_STATUS_TGT_CONN, 0x10);
  hosthal::setAnalogValue(VTG_PIN, 400);       // 20 -> 2.0 V threshold
  expectGetByte(s, 0x7B, PARAM_STATUS_TGT_CONN, 0x00);
  expectGetByte(s, 0x7C, PARAM_STATUS, 0x00);
#else
  // Bare has no VTG ADC: deterministic emulation from PARAM_VTARGET_VAL.
  setByte(s, 0x75, PARAM_VTARGET, 15);         // 1.5 V < 2.0 V threshold
  expectGetByte(s, 0x76, PARAM_STATUS_TGT_CONN, 0x10);
  expectGetByte(s, 0x77, PARAM_STATUS, 0x00);
  out = testutil::send(s, 0x78, {CMD_CHECK_TARGET_CONNECTION});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_CHECK_TARGET_CONNECTION, 0x10,
                                       STATUS_CMD_OK}));
  setByte(s, 0x79, PARAM_VTARGET, 30);         // 3.0 V -> ready
  expectGetByte(s, 0x7A, PARAM_STATUS_TGT_CONN, 0x00);
  setByte(s, 0x7B, PARAM_VTARGET, 0);
  expectGetByte(s, 0x7C, PARAM_STATUS_TGT_CONN, 0x10);
  expectGetByte(s, 0x7D, PARAM_STATUS, 0x00);
#endif

  // PARAM_VTARGET cannot be set while in programming mode (AVR079 11.4).
  Session t = fresh();
  t.progMode = STK_PROGMODE_ISP;
  uint8_t before = t.PARAM_VTARGET_VAL;
  out = testutil::send(t, 0x7E, {CMD_SET_PARAMETER, PARAM_VTARGET, 33});
  expectSimpleResponse(out, 0x7E, CMD_SET_PARAMETER, STATUS_CMD_FAILED);
  CHECK_EQ((int)t.PARAM_VTARGET_VAL, (int)before);
}

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
TEST_CASE(stk600_status_vtg_works_during_and_after_shield_idc06_isp) {
  // Regression C2: shield IDC06 ISP (package 0) used to drive logical pin 0
  // (PF0/A0 = VTG_PIN) push-pull HIGH, corrupting the VTG divider and the
  // PARAM_STATUS / connection sensing. PF0 must stay a plain input during
  // and after ENTER/LEAVE while VTG ADC + status stay live.
  Session s = fresh();
  s.PARAM_SCK_DURATION_VAL = 0;  // hardware-capable 1 MHz SPI divider
  hosthal::setSpiFixedResponse(0x53);
  // Simulate a previously mis-driven PF0 to prove ENTER releases it.
  hosthal::setDdrReg(HAL_PORTF, 0x01);
  hosthal::setPortReg(HAL_PORTF, 0x01);
  hosthal::setAnalogValue(VTG_PIN, 800);  // 4.0 V target present

  std::vector<uint8_t> out = testutil::send(
      s, 0xB0,
      {CMD_ENTER_PROGMODE_ISP, 200, 0, 0, 1, 0, 0x53, 3,
       0xAC, 0x53, 0x00, 0x00});
  expectSimpleResponse(out, 0xB0, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_ISP);
  CHECK_EQ(s.targetISP, true);  // IDC06 path (package 0)
  // PF0/A0 released to input low (no drive, no pull-up) during the session.
  CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTF) & 0x01), 0);
  CHECK_EQ((int)(hosthal::portReg(HAL_PORTF) & 0x01), 0);
  CHECK_EQ((int)frontendReadVTarget(50), 40);  // raw 800 / 20 = 4.0 V
  expectGetByte(s, 0xB1, PARAM_STATUS_TGT_CONN, 0x00);  // powered/connected
  expectGetByte(s, 0xB2, PARAM_STATUS, 0x40);            // PROGMODE only
  hosthal::setAnalogValue(VTG_PIN, 0);                   // target unpowered
  expectGetByte(s, 0xB3, PARAM_STATUS_TGT_CONN, 0x10);
  expectGetByte(s, 0xB4, PARAM_STATUS, 0x50);            // PROGMODE + VTG err
  hosthal::setAnalogValue(VTG_PIN, 800);

  out = testutil::send(s, 0xB5, {CMD_LEAVE_PROGMODE_ISP, 0, 0});
  expectSimpleResponse(out, 0xB5, CMD_LEAVE_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  // PF0/A0 remains input low after LEAVE and status/VTG still report 4.0 V.
  CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTF) & 0x01), 0);
  CHECK_EQ((int)(hosthal::portReg(HAL_PORTF) & 0x01), 0);
  CHECK_EQ((int)frontendReadVTarget(50), 40);
  expectGetByte(s, 0xB6, PARAM_STATUS_TGT_CONN, 0x00);
  expectGetByte(s, 0xB7, PARAM_STATUS, 0x00);
}
#endif

TEST_CASE(stk600_aref_clock_conf_and_reset_params) {
  Session s = fresh();
  expectGetTwoByte(s, 0x80, PARAM2_AREF0, 500);
  expectGetTwoByte(s, 0x81, PARAM2_AREF1, 500);
  setTwo(s, 0x82, PARAM2_AREF0, 449);
  setTwo(s, 0x83, PARAM2_AREF1, 550);
  expectGetTwoByte(s, 0x84, PARAM2_AREF0, 449);
  expectGetTwoByte(s, 0x85, PARAM2_AREF1, 550);
  // AVR079 11.9: maximum 5.50 V (550); values above rejected unchanged.
  std::vector<uint8_t> out = testutil::send(
      s, 0x86, {CMD_SET_PARAMETER, PARAM2_AREF0, 0x02, 0x27});  // 551
  expectSimpleResponse(out, 0x86, CMD_SET_PARAMETER, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.PARAM_AREF0_VAL, 449);
  out = testutil::send(
      s, 0x87, {CMD_SET_PARAMETER, PARAM2_AREF1, 0x02, 0x27});
  expectSimpleResponse(out, 0x87, CMD_SET_PARAMETER, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.PARAM_AREF1_VAL, 550);
  out = testutil::send(s, 0x88, {CMD_SET_PARAMETER, PARAM2_AREF0, 0x01});
  expectSimpleResponse(out, 0x88, CMD_SET_PARAMETER, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.PARAM_AREF0_VAL, 449);

  // STK600 PARAM2_CLOCK_CONF (AVR079 11.11): OCT=11, DAC=0 (0xB000)
  // -> target 2,127,872 Hz; closest D13/PB7 Timer1 setting not exceeding it
  // is pscale 1 (/1), cmatch 3 (8 MHz / (2*4) = 2 MHz).
  frontendClockOutSet(0, 80);  // release any earlier test clock-out state
  expectGetTwoByte(s, 0x89, PARAM2_CLOCK_CONF, 0);
  setTwo(s, 0x8A, PARAM2_CLOCK_CONF, 0xB000);
  expectGetTwoByte(s, 0x8B, PARAM2_CLOCK_CONF, 0xB000);
  CHECK_EQ(hosthal::clockOutActive(), true);
  CHECK_EQ((int)hosthal::clockOutPort(), (int)HAL_PORTB);
  CHECK_EQ((int)hosthal::clockOutMask(), 0x80);
  CHECK_EQ((int)hosthal::clockOutPscale(), 1);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 3);
  // Reserved bits 1:0 are ignored for frequency selection but read back raw.
  setTwo(s, 0x8C, PARAM2_CLOCK_CONF, 0xB003);
  expectGetTwoByte(s, 0x8D, PARAM2_CLOCK_CONF, 0xB003);
  CHECK_EQ((int)hosthal::clockOutPscale(), 1);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 3);
  // OCT=0, DAC=0 -> 1039 Hz target: pscale 3 (/32), cmatch 240
  // (16 MHz / (2 * 32 * 241) = 1037.3 Hz <= 1039 Hz).
  setTwo(s, 0x8E, PARAM2_CLOCK_CONF, 0x0000);
  CHECK_EQ((int)hosthal::clockOutPscale(), 3);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 240);
  frontendClockOutSet(0, 80);  // leave global clock out released

  // PARAM_RESET drives the target reset line raw high/low while idle only.
  Session r = fresh();
  expectGetByte(r, 0x90, PARAM_RESET, 1);
  uint8_t resetPin = IDC06_PIN_RESET;
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  resetPin = IDC06_PIN_RESET;  // package 0 -> IDC06 connector
#endif
  uint8_t port = 0, mask = 0;
  CHECK(frontendLogicalPin(resetPin, port, mask));
  setByte(r, 0x91, PARAM_RESET, 0);
  expectGetByte(r, 0x92, PARAM_RESET, 0);
  CHECK_EQ((int)(hosthal::ddrReg(port) & mask), (int)mask);
  CHECK_EQ((int)(hosthal::portReg(port) & mask), 0);
  setByte(r, 0x93, PARAM_RESET, 1);
  expectGetByte(r, 0x94, PARAM_RESET, 1);
  CHECK_EQ((int)(hosthal::portReg(port) & mask), (int)mask);
  out = testutil::send(r, 0x95, {CMD_SET_PARAMETER, PARAM_RESET, 2});
  expectSimpleResponse(out, 0x95, CMD_SET_PARAMETER, STATUS_CMD_FAILED);
  CHECK_EQ((int)r.paramResetLevel, 1);
  // While in programming mode the parameter is ignored (AVR079 11.22).
  r.progMode = STK_PROGMODE_ISP;
  hosthal::clearEvents();
  out = testutil::send(r, 0x96, {CMD_SET_PARAMETER, PARAM_RESET, 0});
  expectSimpleResponse(out, 0x96, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ((int)r.paramResetLevel, 1);
  CHECK(!cmdtest::hasHardwareActivity());
  // Read-only PARAM_TOPCARD_DETECT has no SET handler.
  out = testutil::send(r, 0x97, {CMD_SET_PARAMETER, PARAM_TOPCARD_DETECT, 0xAA});
  expectSimpleResponse(out, 0x97, CMD_SET_PARAMETER, STATUS_CMD_FAILED);
}
