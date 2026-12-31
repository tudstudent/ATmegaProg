/*
  test_commands_baseline.cpp
  BASELINE golden-response tests for general STK500v2 commands and the
  STKdump UI trace hooks over the fake HAL + fake serial/UI. No protocol
  fixes here: this locks the behavior inherited from b12558f so later
  hardening branches show an explicit, reviewed diff in expectations.
*/

#include <vector>

#include "V2commands.h"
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
using cmdtest::hasHardwareActivity;

TEST_CASE(commands_baseline_sign_on_golden_response) {
  Session s = fresh();
  std::vector<uint8_t> out = testutil::send(s, 0x21, {CMD_SIGN_ON});
  std::vector<uint8_t> expected = {
      MESSAGE_START, 0x21, 0x00, 0x0B, TOKEN, CMD_SIGN_ON, STATUS_CMD_OK,
      0x08, 'S', 'T', 'K', '5', '0', '0', '_', '2', 0x22};
  CHECK_BYTES_EQ(out, expected);
  CHECK_EQ((int)s.seqNum, 0x22);
  CHECK_EQ((int)s.STKError, 0);
}

TEST_CASE(commands_baseline_get_parameter_defaults) {
  struct Entry {
    uint8_t param;
    uint8_t value;
  };
  const Entry table[] = {
      {PARAM_BUILD_NUMBER_LOW, 16}, {PARAM_BUILD_NUMBER_HIGH, 1},
      {PARAM_HW_VER, 2},            {PARAM_SW_MAJOR, 2},
      {PARAM_SW_MINOR, 10},         {PARAM_VTARGET, 50},
      {PARAM_VADJUST, 50},          {PARAM_OSC_PSCALE, 1},
      {PARAM_OSC_CMATCH, 80},       {PARAM_SCK_DURATION, 4},
      {PARAM_RESET_POLARITY, 1},    {PARAM_CONTROLLER_INIT, 0},
      // PARAM_TOPCARD_DETECT is an explicit 0 read-only stub; unknown GET
      // parameters now return STATUS_CMD_FAILED (test_commands_general.cpp).
      {PARAM_TOPCARD_DETECT, 0},
  };
  for (const Entry& e : table) {
    Session s = fresh();
    std::vector<uint8_t> out =
        testutil::send(s, 0x10, {CMD_GET_PARAMETER, e.param});
    CHECK(testutil::frameIsValid(out));
    CHECK_EQ((int)testutil::frameSeq(out), 0x10);
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK, e.value}));
  }
}

TEST_CASE(commands_set_parameter_roundtrip_and_unknown) {
  Session s = fresh();
  std::vector<uint8_t> out =
      testutil::send(s, 0x11, {CMD_SET_PARAMETER, PARAM_VTARGET, 45});
  expectSimpleResponse(out, 0x11, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ((int)s.PARAM_VTARGET_VAL, 45);
  CHECK_EQ((int)s.STKError, 0);

  out = testutil::send(s, 0x12, {CMD_GET_PARAMETER, PARAM_VTARGET});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK, 45}));

  out = testutil::send(s, 0x13, {CMD_SET_PARAMETER, PARAM_RESET_POLARITY, 0});
  expectSimpleResponse(out, 0x13, CMD_SET_PARAMETER, STATUS_CMD_OK);
  CHECK_EQ((int)s.PARAM_RESET_POLARITY_VAL, 0);

  // Unknown SET parameter returns STATUS_CMD_FAILED (0xC0) and latches
  // STKError to the command byte (was 0x82 before the general-params branch).
  out = testutil::send(s, 0x14, {CMD_SET_PARAMETER, 0x77, 0x12});
  expectSimpleResponse(out, 0x14, CMD_SET_PARAMETER, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_SET_PARAMETER);
}

TEST_CASE(commands_load_address_and_short_frame) {
  Session s = fresh();
  std::vector<uint8_t> out =
      testutil::send(s, 0x15, {CMD_LOAD_ADDRESS, 0x12, 0x34, 0x56, 0x78});
  expectSimpleResponse(out, 0x15, CMD_LOAD_ADDRESS, STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0x12345678);

  // Short LOAD_ADDRESS fails validation before reading bytes: the address
  // stays unchanged and STKError is latched (no stale-buffer read).
  out = testutil::send(s, 0x16, {CMD_LOAD_ADDRESS, 0xAB});
  expectSimpleResponse(out, 0x16, CMD_LOAD_ADDRESS, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_LOAD_ADDRESS);
  CHECK_EQ(s.STKP_address, (uint32_t)0x12345678);
}

TEST_CASE(commands_known_general_commands_and_generic_unknown_status) {
  Session s = fresh();
  // 0x04/0x05/0x07 are known AVR068 commands: malformed bodies return
  // STATUS_CMD_FAILED (0xC0) and latch STKError to the command byte.
  std::vector<uint8_t> out =
      testutil::send(s, 0x17, {CMD_SET_DEVICE_PARAMETERS, 0x41, 0, 1, 0, 1});
  expectSimpleResponse(out, 0x17, CMD_SET_DEVICE_PARAMETERS, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_SET_DEVICE_PARAMETERS);

  out = testutil::send(s, 0x18, {CMD_OSCCAL, 0x00});
  expectSimpleResponse(out, 0x18, CMD_OSCCAL, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_OSCCAL);

  out = testutil::send(s, 0x19, {CMD_FIRMWARE_UPGRADE, 0x00});
  expectSimpleResponse(out, 0x19, CMD_FIRMWARE_UPGRADE, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_FIRMWARE_UPGRADE);

  // Unknown command byte: STATUS_CMD_UNKNOWN (0xC9) + STKError = cmd; the
  // "FAILED" uiTraceLine is unchanged.
  out = testutil::send(s, 0x1A, {0x7F, 0x00, 0x11});
  expectSimpleResponse(out, 0x1A, 0x7F, STATUS_CMD_UNKNOWN);
  CHECK_EQ((int)s.STKError, 0x7F);
}

TEST_CASE(commands_set_control_stack_stored) {
  Session s = fresh();
  std::vector<uint8_t> body = {CMD_SET_CONTROL_STACK};
  for (int i = 0; i < 32; i++) body.push_back((uint8_t)(i * 7 + 3));
  std::vector<uint8_t> out = testutil::send(s, 0x1B, body);
  expectSimpleResponse(out, 0x1B, CMD_SET_CONTROL_STACK, STATUS_CMD_OK);
  CHECK(!hasHardwareActivity());
  CHECK_EQ(s.controlStackLoaded, true);
  for (int i = 0; i < 32; i++) CHECK_EQ((int)s.controlStack[i], (int)(uint8_t)(i * 7 + 3));
  // No HVPP engine change in this branch: stored only, fixed-pin engine stays.
  CHECK_EQ((int)s.HVPP.PAGEL, 0);
  CHECK_EQ(s.STKP_address, (uint32_t)0);
}

TEST_CASE(commands_baseline_hvpp_enter_package_behavior) {
  Session s = fresh();
  s.currentMCUpackage = 0;
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  // Shield: no ZIF package selected -> STATUS_CMD_FAILED (AVR068 5.3.1 /
  // AVR079 5.1 allow only OK/FAILED for ENTER_PROGMODE_PP).
  std::vector<uint8_t> out =
      testutil::send(s, 0x1C, {CMD_ENTER_PROGMODE_PP, 10, 0, 6, 0, 0, 0, 0});
  expectSimpleResponse(out, 0x1C, CMD_ENTER_PROGMODE_PP, STATUS_CMD_FAILED);
  CHECK_EQ((int)s.STKError, CMD_ENTER_PROGMODE_PP);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK(!hasHardwareActivity());
#else
  // Bare: ENTER uses the target-independent fixed-signal HVPP fixture and
  // selects its profile 10 as the active session package so virtual card
  // queries are deterministic (0x05/0xF1) with no stale carryover.
  frontendInit();
  hosthal::driveExternal(HAL_PORTC, 0x80, 0x80);  // RDY/BSY PC7 high
  std::vector<uint8_t> out =
      testutil::send(s, 0x1C, {CMD_ENTER_PROGMODE_PP, 10, 0, 6, 0, 0, 0, 0});
  expectSimpleResponse(out, 0x1C, CMD_ENTER_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ((int)s.currentMCUpackage, (int)ATMEGAPROG_BARE_HVPP_PROFILE);
  CHECK_EQ((int)s.currentMCU.size, 40);    // generic fixture profile loaded
  CHECK_EQ((int)s.HVPP.PAGEL, 9);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_HVPP);
  out = testutil::send(s, 0x1D, {CMD_LEAVE_PROGMODE_PP, 0, 0});
  expectSimpleResponse(out, 0x1D, CMD_LEAVE_PROGMODE_PP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
#endif
}

TEST_CASE(commands_baseline_ui_trace_hooks) {
  Session s = fresh();
  s.STKdump = true;
  s.newClear = true;
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  hosthal::clearUiEvents();
  std::vector<uint8_t> out = testutil::send(s, 0x50, {CMD_SIGN_ON});
  CHECK(testutil::frameIsValid(out));
  CHECK(!hosthal::uiEvents().empty());
  if (!hosthal::uiEvents().empty()) {
    const hosthal::UiEvent& e = hosthal::uiEvents()[0];
    CHECK(e.kind == hosthal::UiEvent::UiTraceCommand);
    CHECK_EQ((int)e.a, (int)CMD_SIGN_ON);
    CHECK_EQ((int)e.b, 1);  // STKdump
    CHECK_EQ((int)e.c, 1);  // newClear was true before the trace
  }
  CHECK_EQ(s.newClear, false);  // lcdClear() side effect emulated by fake UI
  CHECK_EQ((int)s.viewMode, (int)VIEW_MODE_NONE);

  // LEAVE_PROGMODE_ISP is gated on ISP progMode: enter ISP first.
  hosthal::clearUiEvents();
  hosthal::setSpiFixedResponse(0x53);
  s.PARAM_SCK_DURATION_VAL = 0;  // hardware-capable 1 MHz SPI divider
  out = testutil::send(
      s, 0x4F,
      {CMD_ENTER_PROGMODE_ISP, 200, 100, 25, 2, 0, 0x53, 3, 0xAC, 0x53, 0, 0});
  CHECK(testutil::frameIsValid(out));
  hosthal::clearUiEvents();
  out = testutil::send(s, 0x51, {CMD_LEAVE_PROGMODE_ISP, 0, 0});
  bool sawEndIsp = false;
  for (const hosthal::UiEvent& e : hosthal::uiEvents()) {
    if (e.kind == hosthal::UiEvent::UiTraceLine && e.text == "EndISP") {
      sawEndIsp = true;
      CHECK_EQ((int)e.a, 1);
    }
  }
  CHECK(sawEndIsp);

  hosthal::clearUiEvents();
  out = testutil::send(s, 0x52, {CMD_SET_PARAMETER, PARAM_VTARGET, 50});
  bool sawParam = false;
  for (const hosthal::UiEvent& e : hosthal::uiEvents()) {
    if (e.kind == hosthal::UiEvent::UiTraceParam) {
      sawParam = true;
      CHECK_EQ((int)e.a, (int)PARAM_VTARGET);
      CHECK_EQ((int)e.b, 1);
    }
  }
  CHECK(sawParam);

  hosthal::clearUiEvents();
  out = testutil::send(s, 0x53, {0x7F});
  bool sawFailed = false;
  for (const hosthal::UiEvent& e : hosthal::uiEvents()) {
    if (e.kind == hosthal::UiEvent::UiTraceLine && e.text == "FAILED") sawFailed = true;
  }
  CHECK(sawFailed);

  // ENTER_PROGMODE_ISP traces the remaining sync loop count with uiTraceHex(loops, '#').
  hosthal::clearUiEvents();
  hosthal::setSpiFixedResponse(0x53);
  s.PARAM_SCK_DURATION_VAL = 0;  // hardware-capable 1 MHz SPI divider
  out = testutil::send(
      s, 0x54, {CMD_ENTER_PROGMODE_ISP, 200, 100, 25, 2, 0, 0x53, 3, 0xAC, 0x53, 0, 0});
  CHECK(testutil::frameIsValid(out));
  bool sawHex = false;
  for (const hosthal::UiEvent& e : hosthal::uiEvents()) {
    if (e.kind == hosthal::UiEvent::UiTraceHex) {
      sawHex = true;
      CHECK_EQ((int)e.a, 1);                        // loops after one poll: 2 - 1 = 1
      CHECK_EQ((int)(e.b >> 8), (int)'#');          // suffix
      CHECK_EQ((int)(e.b & 0xFF), 1);               // STKdump flag
    }
  }
  CHECK(sawHex);
#else
  hosthal::clearUiEvents();
  std::vector<uint8_t> out = testutil::send(s, 0x50, {CMD_SIGN_ON});
  CHECK(testutil::frameIsValid(out));
  CHECK(hosthal::uiEvents().empty());
  CHECK_EQ(s.newClear, true);  // bare UI stubs are no-ops: newClear untouched
#endif
}
