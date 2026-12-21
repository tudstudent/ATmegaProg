/*
  test_debugwire_enter.cpp
  debugWIRE mode/capability/SET_PARAM/gating tests and bit-level ENTER/LEAVE
  tests with FakeDebugWireTarget: open-drain pin, BREAK/0x55 auto-baud at
  several target bit times, timeout/wrong-sync/collision/error injection,
  0x06 disable restoring RESET/ISP, two-stage DWEN behaviour, VCC never
  driven and both frontend pin maps.
*/

#include <vector>

#include "V2commands.h"
#include "config.h"
#include "frontends/frontend.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "test_runner.h"
#include "commands_test_utils.h"
#include "xprog_test_utils.h"
#include "debugwire_test_utils.h"

using namespace xprogtest;
using namespace dwtest;
using cmdtest::fresh;
using cmdtest::expectSimpleResponse;

namespace {

bool everPinHighDrive(uint8_t logicalPin) {
  if (!pinMapped(logicalPin)) return false;
  const uint8_t port = adapterPort(logicalPin);
  const uint8_t mask = adapterMask(logicalPin);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  uint8_t ddr = 0;
  uint8_t out = 0;
  for (size_t i = 0; i < ev.size(); i++) {
    if (ev[i].a != port) continue;
    if (ev[i].type == hosthal::EventType::DdrWrite) ddr = (uint8_t)ev[i].b;
    if (ev[i].type == hosthal::EventType::PortWrite) out = (uint8_t)ev[i].b;
    if ((ddr & mask) != 0 && (out & mask) != 0) return true;
  }
  return false;
}

void checkNoDriveHighNoVcc(const FakeDebugWireTarget& target) {
  CHECK(!target.hostDroveHighOnDw());
  CHECK(!target.vccEverDriven());
  CHECK(!everPinHighDrive(DEBUGWIRE_PIN_DATA));
  CHECK(!everPinOutput(XPROG_PIN_VCC));
}

void checkOtherXprogPinsUntouched() {
  CHECK(!everPinOutput(XPROG_PIN_CLK));
  CHECK(!everPinOutput(XPROG_PIN_DATA));
  CHECK(!everPinOutput(XPROG_PIN_RESET));
}

}  // namespace

TEST_CASE(debugwire_capability_mode_and_params) {
  CHECK_EQ(g_frontendCaps.hasDebugWire, true);
  CHECK_EQ((int)XPRG_MODE_DEBUGWIRE, 4);
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
  CHECK_EQ((int)DEBUGWIRE_PIN_DATA, 39);
  CHECK_EQ((int)frontendPinPort(DEBUGWIRE_PIN_DATA), (int)HAL_PORTE);
  CHECK_EQ((int)frontendPinMask(DEBUGWIRE_PIN_DATA), (int)(1u << 4));
  // frontendInit releases the dedicated D2/PE4 pin to input low.
  hosthal::reset();
  hosthal::setDdrReg(HAL_PORTE, 0xFF);
  hosthal::setPortReg(HAL_PORTE, 0xFF);
  frontendInit();
  CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTE) & (1u << 4)), 0);
  CHECK_EQ((int)(hosthal::portReg(HAL_PORTE) & (1u << 4)), 0);
#else
  CHECK_EQ((int)DEBUGWIRE_PIN_DATA, (int)IDC06_PIN_RESET);
  uint8_t port = 0xFF, mask = 0;
  CHECK(frontendLogicalPin(DEBUGWIRE_PIN_DATA, port, mask));
  CHECK_EQ((int)mask, (int)(1u << (DEBUGWIRE_PIN_DATA & 7)));
#endif

  Session s = fresh();
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0x10, {CMD_XPROG_SETMODE, XPRG_MODE_DEBUGWIRE});
  expectSimpleResponse(out, 0x10, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_DEBUGWIRE);
  // Trailing bytes ignored like PDI/TPI/UPDI; no pin activity on SETMODE.
  out = testutil::send(s, 0x11,
                       {CMD_XPROG_SETMODE, XPRG_MODE_DEBUGWIRE, 0xAA});
  expectSimpleResponse(out, 0x11, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  CHECK(!cmdtest::hasHardwareActivity());

  const uint8_t badModes[] = {0x05, 0xFF};
  uint8_t seq = 0x12;
  for (uint8_t mode : badModes) {
    out = testutil::send(s, seq, {CMD_XPROG_SETMODE, mode});
    expectSimpleResponse(out, seq, CMD_XPROG_SETMODE, STATUS_CMD_FAILED);
    CHECK_EQ((int)s.STKError, CMD_XPROG_SETMODE);
    CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_DEBUGWIRE);
    seq++;
  }
  out = testutil::send(s, seq, {CMD_XPROG_SETMODE});
  expectSimpleResponse(out, seq, CMD_XPROG_SETMODE, STATUS_CMD_FAILED);
  CHECK(!cmdtest::hasHardwareActivity());

  // SET_PARAM storage/validation for the debugWIRE vendor parameters.
  hosthal::clearEvents();
  out = testutil::send(s, 0x20, param8Body(XPRG_PARAM_DW_DWDR_ADDR, 0x31));
  expectXprog(out, 0x20, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.dwDwdrAddr, 0x31);
  out = testutil::send(s, 0x21, param8Body(XPRG_PARAM_DW_SPMCSR_ADDR, 0x37));
  expectXprog(out, 0x21, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.dwSpmcsrAddr, 0x37);
  out = testutil::send(s, 0x22,
                       param4Body(XPRG_PARAM_DW_EEPROM_REGS, 0x22, 0x21,
                                  0x1F, 0x20));
  expectXprog(out, 0x22, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.dwEepRegs[0], 0x22);
  CHECK_EQ((int)s.dwEepRegs[1], 0x21);
  CHECK_EQ((int)s.dwEepRegs[2], 0x1F);
  CHECK_EQ((int)s.dwEepRegs[3], 0x20);
  out = testutil::send(s, 0x23, param16Body(XPRG_PARAM_DW_SPM_PC, 0x3F00));
  expectXprog(out, 0x23, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.dwSpmPc, 0x3F00);

  // Illegal I/O addresses are rejected without mutating state.
  out = testutil::send(s, 0x24, param8Body(XPRG_PARAM_DW_DWDR_ADDR, 0x40));
  expectXprog(out, 0x24, XPRG_CMD_SET_PARAM, XPRG_ERR_ILLEGAL_PARAM);
  CHECK_EQ((int)s.dwDwdrAddr, 0x31);
  out = testutil::send(s, 0x25, param8Body(XPRG_PARAM_DW_SPMCSR_ADDR, 0xFF));
  expectXprog(out, 0x25, XPRG_CMD_SET_PARAM, XPRG_ERR_ILLEGAL_PARAM);
  CHECK_EQ((int)s.dwSpmcsrAddr, 0x37);
  out = testutil::send(s, 0x26,
                       param4Body(XPRG_PARAM_DW_EEPROM_REGS, 0x22, 0x40,
                                  0x1F, 0x20));
  expectXprog(out, 0x26, XPRG_CMD_SET_PARAM, XPRG_ERR_ILLEGAL_PARAM);
  CHECK_EQ((int)s.dwEepRegs[1], 0x21);
  // debugWIRE D0 carries a full 16-bit word PC (0..0xFFFF); 0 is stored but
  // remains an unconfigured SPM PC for flash page programming.
  out = testutil::send(s, 0x27, param16Body(XPRG_PARAM_DW_SPM_PC, 0x8000));
  expectXprog(out, 0x27, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.dwSpmPc, 0x8000);
  out = testutil::send(s, 0x28, param16Body(XPRG_PARAM_DW_SPM_PC, 0xFFFF));
  expectXprog(out, 0x28, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.dwSpmPc, 0xFFFF);
  out = testutil::send(s, 0x29, param16Body(XPRG_PARAM_DW_SPM_PC, 0x0000));
  expectXprog(out, 0x29, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.dwSpmPc, 0x0000);
  out = testutil::send(s, 0x2A, param16Body(XPRG_PARAM_DW_SPM_PC, 0x3F00));
  expectXprog(out, 0x2A, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK_EQ((int)s.dwSpmPc, 0x3F00);

  const std::vector<std::vector<uint8_t> > badParams = {
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_DW_DWDR_ADDR},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_DW_DWDR_ADDR, 0x31, 0x00},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_DW_SPMCSR_ADDR},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_DW_EEPROM_REGS, 1, 2, 3},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_DW_EEPROM_REGS, 1, 2, 3, 4, 5},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_DW_SPM_PC, 0x3F},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_DW_SPM_PC, 0, 0x3F, 0},
      {CMD_XPROG, XPRG_CMD_SET_PARAM, 0x7F, 0x00},
  };
  seq = 0x30;
  for (const std::vector<uint8_t>& body : badParams) {
    out = testutil::send(s, seq++, body);
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                XPRG_ERR_FAILED);
  }
  CHECK_EQ((int)s.dwDwdrAddr, 0x31);
  CHECK_EQ((int)s.dwSpmcsrAddr, 0x37);
  CHECK_EQ((int)s.dwSpmPc, 0x3F00);
  CHECK(!cmdtest::hasHardwareActivity());
}

TEST_CASE(debugwire_leave_and_data_gating_no_activity) {
  Session s = fresh();
  setModeDebugWire(s, 0x10);
  hosthal::clearEvents();

  // Idempotent LEAVE before ENTER: pin-silent OK.
  std::vector<uint8_t> out =
      testutil::send(s, 0x11, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  expectXprog(out, 0x11, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK(!cmdtest::hasHardwareActivity());

  // Data commands require an active debugWIRE session.
  const std::vector<std::vector<uint8_t> > gated = {
      eraseBody(XPRG_ERASE_CHIP, 0),
      writeBody(XPRG_MEM_TYPE_DATA, 0, 0x0100, {0x12}),
      writeBody(XPRG_MEM_TYPE_APPL, 0, 0, {0x12, 0x34}),
      writeBody(XPRG_MEM_TYPE_EEPROM, 0, 0, {0x12}),
      writeBody(XPRG_MEM_TYPE_DEBUGWIRE_REGS, 0, 0, {0x12}),
      writeBody(XPRG_MEM_TYPE_DEBUGWIRE_ID, 0, 0, {0x12}),
      readBody(XPRG_MEM_TYPE_DATA, 0x0100, 1),
      readBody(XPRG_MEM_TYPE_APPL, 0, 1),
      readBody(XPRG_MEM_TYPE_DEBUGWIRE_ID, 0, 3),
      readBody(XPRG_MEM_TYPE_DEBUGWIRE_REGS, 0, 4),
      {CMD_XPROG, XPRG_CMD_CRC, XPRG_CRC_APP},
  };
  uint8_t seq = 0x12;
  for (const std::vector<uint8_t>& body : gated) {
    expectXprogNoActivity(s, seq++, body, body[1], XPRG_ERR_FAILED);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  }

  // Malformed/truncated requests are rejected before any pin activity.
  const std::vector<std::vector<uint8_t> > malformed = {
      {CMD_XPROG},
      {CMD_XPROG, XPRG_CMD_ERASE, XPRG_ERASE_CHIP, 0, 0, 0},
      {CMD_XPROG, XPRG_CMD_WRITE_MEM},
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_DATA, 0,
       0, 0, 0, 0, 0, 0},
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_DATA, 0,
       0, 0, 0, 0, 0, 1},
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_DATA, 0,
       0, 0, 0, 0, 1, 1, 0},
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, 0x0B, 0,
       0, 0, 0, 0, 0, 1, 0},
      {CMD_XPROG, XPRG_CMD_READ_MEM},
      {CMD_XPROG, XPRG_CMD_READ_MEM, XPRG_MEM_TYPE_DATA, 0, 0, 0, 0, 0},
      {CMD_XPROG, XPRG_CMD_READ_MEM, XPRG_MEM_TYPE_DATA,
       0, 0, 0, 0, 1, 1},
      {CMD_XPROG, XPRG_CMD_READ_MEM, XPRG_MEM_TYPE_FUSE,
       0, 0, 0, 0, 0, 1},
      {CMD_XPROG, 0x7F, 0x00},
  };
  for (const std::vector<uint8_t>& body : malformed) {
    const uint8_t sub = body.size() > 1 ? body[1] : 0;
    expectXprogNoActivity(s, seq++, body, sub, XPRG_ERR_FAILED);
  }
}

TEST_CASE(debugwire_enter_autobaud_leave_two_stage) {
  const uint8_t bitTimes[] = {8, 16, 128};  // 16 MHz, 8 MHz, 1 MHz targets
  for (uint8_t bitUs : bitTimes) {
    Session s = fresh();
    FakeDebugWireTarget target;
    target.setBitUs(bitUs);
    target.setSignature(0x1E, 0x95, 0x0F);
    hosthal::clearEvents();
    enterDebugWire(s, target, 0x10);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_DEBUGWIRE);
    CHECK_EQ((int)s.dwBitUs, (int)bitUs);
    CHECK(target.breakCount() >= 1);
    CHECK(target.debugWireActive());
    CHECK(dwPinReleased());
    checkOtherXprogPinsUntouched();
    checkNoDriveHighNoVcc(target);

    // LEAVE sends 0x06: debugWIRE disabled, RESET/ISP usable until power
    // cycle, DWEN fuse still programmed.
    std::vector<uint8_t> out =
        testutil::send(s, 0x20, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
    expectXprog(out, 0x20, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
    CHECK_EQ((int)s.dwBitUs, 0);
    CHECK(target.lastDisableSent());
    CHECK(!target.debugWireActive());
    CHECK(target.resetUsable());
    CHECK(target.ispUsable());
    CHECK(target.dwenFuse());
    CHECK(dwPinReleased());
    checkOtherXprogPinsUntouched();
    checkNoDriveHighNoVcc(target);

    // Second LEAVE is idempotent and pin-silent.
    hosthal::clearEvents();
    out = testutil::send(s, 0x21, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
    expectXprog(out, 0x21, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
    CHECK(!cmdtest::hasHardwareActivity());

    // Stage 1: DWEN still programmed -> power cycle re-enters debugWIRE.
    target.powerCycle();
    CHECK(target.debugWireActive());
    CHECK(!target.resetUsable());
    CHECK(!target.ispUsable());

    // Enter again after reset/power cycle, then disable and clear DWEN via
    // ISP; stage 2: power cycle now leaves normal RESET/ISP usable.
    enterDebugWire(s, target, 0x30);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_DEBUGWIRE);
    out = testutil::send(s, 0x40, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
    expectXprog(out, 0x40, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
    target.clearDwenFuseViaIsp();
    CHECK(!target.dwenFuse());
    target.powerCycle();
    CHECK(!target.debugWireActive());
    CHECK(target.resetUsable());
    CHECK(target.ispUsable());
    checkNoDriveHighNoVcc(target);
  }
}

TEST_CASE(debugwire_enter_timeout_wrong_sync_and_collision) {
  {
    Session s = fresh();
    FakeDebugWireTarget target;
    target.setNeverRespond(true);
    hosthal::clearEvents();
    enterDebugWireStatus(s, target, 0x10, XPRG_ERR_TIMEOUT);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
    CHECK(target.breakCount() >= 2);  // bounded BREAK retry attempts
    CHECK(dwPinReleased());
    checkOtherXprogPinsUntouched();
    checkNoDriveHighNoVcc(target);
  }
  {
    Session s = fresh();
    FakeDebugWireTarget target;
    target.setWrongSyncByte(true);
    hosthal::clearEvents();
    enterDebugWireStatus(s, target, 0x20, XPRG_ERR_FAILED);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
    CHECK(dwPinReleased());
    checkNoDriveHighNoVcc(target);
  }
  {
    // Open-drain collision: target holds the dW line low while the host
    // sends a command bit '1' -> XPRG_ERR_COLLISION.
    Session s = fresh();
    FakeDebugWireTarget target;
    enterDebugWire(s, target, 0x10);
    target.setHoldLineLow(true);
    hosthal::clearEvents();
    std::vector<uint8_t> out =
        testutil::send(s, 0x30, readBody(XPRG_MEM_TYPE_DEBUGWIRE_ID, 0, 3));
    expectXprog(out, 0x30, XPRG_CMD_READ_MEM, XPRG_ERR_COLLISION);
    target.setHoldLineLow(false);
  }
  {
    // Stop-bit framing corruption on the ID response -> FAILED.
    Session s = fresh();
    FakeDebugWireTarget target;
    enterDebugWire(s, target, 0x10);
    target.corruptNextStop();
    std::vector<uint8_t> out =
        testutil::send(s, 0x40, readBody(XPRG_MEM_TYPE_DEBUGWIRE_ID, 0, 2));
    expectXprog(out, 0x40, XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
    CHECK(target.corruptedResponses() >= 1);
  }
  {
    // Dropped response -> bounded TIMEOUT.
    Session s = fresh();
    FakeDebugWireTarget target;
    enterDebugWire(s, target, 0x10);
    target.dropNextResponse();
    std::vector<uint8_t> out =
        testutil::send(s, 0x50, readBody(XPRG_MEM_TYPE_DEBUGWIRE_ID, 0, 3));
    expectXprog(out, 0x50, XPRG_CMD_READ_MEM, XPRG_ERR_TIMEOUT);
  }
}
