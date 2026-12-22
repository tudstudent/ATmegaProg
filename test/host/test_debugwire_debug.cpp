/*
  test_debugwire_debug.cpp
  debugWIRE debugger/OCD vendor extension (XPRG_CMD_DW_* 0x20..0x2B):
  status/PC read/write, single-step, offline instruction execution, run/step
  over BREAK, hardware comparator run-to, continue/halt/timeout, target reset,
  WAIT_STOP, register/SP/SREG/SRAM access with PC preservation, validation /
  running-state gating, and LEAVE while running.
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

namespace {

void enterConfigured(Session& s, FakeDebugWireTarget& target,
                     uint16_t flashPage = 16, uint8_t seq = 0x10) {
  setModeDebugWire(s, seq);
  uint8_t q = (uint8_t)(seq + 1);
  configureDw(s, q, flashPage, 0x3F00);
  target.setFlashPageSize(flashPage);
  target.attach();
  std::vector<uint8_t> out =
      testutil::send(s, q++, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, (uint8_t)(q - 1), XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
}

std::vector<uint8_t> dwCmd(uint8_t subcmd,
                           const std::vector<uint8_t>& payload = {}) {
  std::vector<uint8_t> b = {CMD_XPROG, subcmd};
  b.insert(b.end(), payload.begin(), payload.end());
  return b;
}

std::vector<uint8_t> statusRec(uint8_t state, uint8_t cause, uint16_t pc) {
  return {state, cause, (uint8_t)(pc >> 8), (uint8_t)pc};
}

void setFlashWord(FakeDebugWireTarget& t, uint16_t wordAddr, uint16_t op) {
  t.setFlash((uint32_t)wordAddr * 2u,
             {(uint8_t)(op & 0xFF), (uint8_t)(op >> 8)});
}

const uint16_t kNop = 0x0000;
const uint16_t kBreak = 0x9598;
const uint16_t kRjmpSelf = 0xCFFF;  // rjmp -1

}  // namespace

TEST_CASE(debugwire_debug_status_pc_and_validation) {
  Session s = fresh();
  FakeDebugWireTarget target;
  enterConfigured(s, target, 16, 0x10);
  uint8_t seq = 0x30;

  // Enter leaves the target stopped at PC 0 (F0 PC+1 corrected to 0).
  std::vector<uint8_t> out =
      testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_GET_STATUS));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_GET_STATUS, XPRG_ERR_OK,
              statusRec(XPRG_DW_STATE_STOPPED, XPRG_DW_CAUSE_STOP, 0));
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_READ_PC));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_READ_PC, XPRG_ERR_OK,
              {0x00, 0x00});

  // WRITE_PC sends D0; READ_PC reads back the word address.
  out = testutil::send(s, seq++,
                       dwCmd(XPRG_CMD_DW_WRITE_PC, {0x12, 0x34}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_WRITE_PC, XPRG_ERR_OK);
  CHECK_EQ((int)target.pc(), 0x1234);
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_READ_PC));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_READ_PC, XPRG_ERR_OK,
              {0x12, 0x34});
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_GET_STATUS));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_GET_STATUS, XPRG_ERR_OK,
              statusRec(XPRG_DW_STATE_STOPPED, XPRG_DW_CAUSE_STOP, 0x1234));

  // Malformed command lengths / unknown flags / oversized wait reject with
  // no wire activity before any mutation.
  const std::vector<std::vector<uint8_t> > badLen = {
      dwCmd(XPRG_CMD_DW_GET_STATUS, {0x00}),
      dwCmd(XPRG_CMD_DW_HALT, {0x00}),
      dwCmd(XPRG_CMD_DW_CONTINUE),
      dwCmd(XPRG_CMD_DW_CONTINUE, {0x00, 0x00}),
      dwCmd(XPRG_CMD_DW_STEP),
      dwCmd(XPRG_CMD_DW_RESET, {0x00}),
      dwCmd(XPRG_CMD_DW_READ_PC, {0x00}),
      dwCmd(XPRG_CMD_DW_WRITE_PC, {0x12}),
      dwCmd(XPRG_CMD_DW_RUN_TO, {0x00, 0x00, 0x01}),
      dwCmd(XPRG_CMD_DW_SET_HWBP, {0x00}),
      dwCmd(XPRG_CMD_DW_GET_HWBP, {0x00}),
      dwCmd(XPRG_CMD_DW_EXEC_INSTR, {0x00}),
      dwCmd(XPRG_CMD_DW_WAIT_STOP, {0x00}),
      dwCmd(0x2C),
  };
  for (const std::vector<uint8_t>& body : badLen) {
    expectXprogNoActivity(s, seq++, body, body[1], XPRG_ERR_FAILED);
  }
  const std::vector<std::vector<uint8_t> > badValue = {
      dwCmd(XPRG_CMD_DW_CONTINUE, {0x80, 0x00, 0x10}),
      dwCmd(XPRG_CMD_DW_CONTINUE, {0x00, 0xEA, 0x61}),  // 60001 ms
      dwCmd(XPRG_CMD_DW_STEP, {0x02}),  // HWBP flag invalid for step
      dwCmd(XPRG_CMD_DW_RUN_TO, {0x02, 0x00, 0x01, 0x00, 0x10}),
      dwCmd(XPRG_CMD_DW_WAIT_STOP, {0xEA, 0x61}),
  };
  for (const std::vector<uint8_t>& body : badValue) {
    expectXprogNoActivity(s, seq++, body, body[1],
                          XPRG_ERR_ILLEGAL_PARAM);
  }
  CHECK_EQ((int)target.pc(), 0x1234);
}

TEST_CASE(debugwire_debug_step_exec_instr_and_state_access) {
  Session s = fresh();
  FakeDebugWireTarget target;
  setFlashWord(target, 0, kNop);
  setFlashWord(target, 1, kNop);
  setFlashWord(target, 2, kBreak);
  setFlashWord(target, 3, kNop);
  enterConfigured(s, target, 16, 0x10);
  uint8_t seq = 0x30;

  // STEP executes one instruction at PC and stops with BREAK/0x55; F0+1 is
  // corrected to the next word PC.
  std::vector<uint8_t> out =
      testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_STEP, {0x00}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_STEP, XPRG_ERR_OK,
              statusRec(XPRG_DW_STATE_STOPPED, XPRG_DW_CAUSE_STOP, 1));
  CHECK_EQ((int)target.pc(), 1);

  // Offline D2+0x23 execution of the instruction at PC advances PC too.
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_WRITE_PC, {0x00, 0x00}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_WRITE_PC, XPRG_ERR_OK);
  out = testutil::send(s, seq++,
                       dwCmd(XPRG_CMD_DW_EXEC_INSTR, {0x00, 0x00}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_EXEC_INSTR, XPRG_ERR_OK,
              statusRec(XPRG_DW_STATE_STOPPED, XPRG_DW_CAUSE_STOP, 1));
  CHECK_EQ((int)target.pc(), 1);
  // BREAK and two-word instruction opcodes are rejected before wire activity.
  expectXprogNoActivity(s, seq++,
                        dwCmd(XPRG_CMD_DW_EXEC_INSTR, {0x95, 0x98}),
                        XPRG_CMD_DW_EXEC_INSTR, XPRG_ERR_ILLEGAL_PARAM);
  expectXprogNoActivity(s, seq++,
                        dwCmd(XPRG_CMD_DW_EXEC_INSTR, {0x94, 0x0C}),
                        XPRG_CMD_DW_EXEC_INSTR, XPRG_ERR_ILLEGAL_PARAM);
  expectXprogNoActivity(s, seq++,
                        dwCmd(XPRG_CMD_DW_EXEC_INSTR, {0x90, 0x00}),
                        XPRG_CMD_DW_EXEC_INSTR, XPRG_ERR_ILLEGAL_PARAM);

  // Stepping at a BREAK opcode stops at the same PC.
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_WRITE_PC, {0x00, 0x02}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_WRITE_PC, XPRG_ERR_OK);
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_STEP, {0x00}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_STEP, XPRG_ERR_OK,
              statusRec(XPRG_DW_STATE_STOPPED, XPRG_DW_CAUSE_STOP, 2));
  CHECK_EQ((int)target.pc(), 2);

  // CPU registers, SP (data 0x5D/0x5E) and SREG (0x5F) are accessible in the
  // stopped state; memory accesses clobber D0/Z/r0 on the wire, but the
  // architectural PC stays cached and READ_PC restores it via D0.
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_WRITE_PC, {0x01, 0x23}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_WRITE_PC, XPRG_ERR_OK);
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_DEBUGWIRE_REGS, 0, 10, {0x5A, 0xA5}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_DATA, 0, 0x5D, {0x00, 0x08, 0x80}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.sram(0x5D), 0x00);
  CHECK_EQ((int)target.sram(0x5E), 0x08);
  CHECK_EQ((int)target.sram(0x5F), 0x80);
  out = testutil::send(s, seq++, readBody(XPRG_MEM_TYPE_DEBUGWIRE_REGS, 10, 2));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_READ_MEM, XPRG_ERR_OK,
              {0x5A, 0xA5});
  out = testutil::send(s, seq++, readBody(XPRG_MEM_TYPE_DATA, 0x5D, 3));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_READ_MEM, XPRG_ERR_OK,
              {0x00, 0x08, 0x80});
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_READ_PC));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_READ_PC, XPRG_ERR_OK,
              {0x01, 0x23});
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_GET_STATUS));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_GET_STATUS, XPRG_ERR_OK,
              statusRec(XPRG_DW_STATE_STOPPED, XPRG_DW_CAUSE_STOP, 0x0123));
}

TEST_CASE(debugwire_debug_continue_breakpoints_and_wait_stop) {
  Session s = fresh();
  FakeDebugWireTarget target;
  setFlashWord(target, 0, kNop);
  setFlashWord(target, 1, kNop);
  setFlashWord(target, 2, kNop);
  setFlashWord(target, 3, kBreak);
  setFlashWord(target, 4, kNop);
  enterConfigured(s, target, 16, 0x10);
  uint8_t seq = 0x30;

  // CONTINUE runs until the software BREAK opcode and stops with PC=3;
  // the host identifies the software breakpoint by reading flash 0x9598.
  std::vector<uint8_t> out =
      testutil::send(s, seq++,
                     dwCmd(XPRG_CMD_DW_CONTINUE, {0x00, 0x00, 0x64}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_CONTINUE, XPRG_ERR_OK,
              statusRec(XPRG_DW_STATE_STOPPED, XPRG_DW_CAUSE_STOP, 3));
  CHECK(!target.running());
  CHECK_EQ((int)target.pc(), 3);
  out = testutil::send(s, seq++, readBody(XPRG_MEM_TYPE_APPL, 6, 2));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_READ_MEM, XPRG_ERR_OK,
              {0x98, 0x95});

  // Continue from a BREAK after removing it (flash RMW partial-page write):
  // step executes the restored NOP and advances to 4.
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 6, {0x00, 0x00}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_WRITE_PC, {0x00, 0x03}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_WRITE_PC, XPRG_ERR_OK);
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_STEP, {0x00}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_STEP, XPRG_ERR_OK,
              statusRec(XPRG_DW_STATE_STOPPED, XPRG_DW_CAUSE_STOP, 4));
  CHECK_EQ((int)target.pc(), 4);

  // Hardware comparator run-to: D1 stores the breakpoint and 0x61 arms it.
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_SET_HWBP, {0x00, 0x02}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_SET_HWBP, XPRG_ERR_OK);
  CHECK_EQ((int)target.hwbp(), 2);
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_GET_HWBP));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_GET_HWBP, XPRG_ERR_OK,
              {0x00, 0x02});
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_WRITE_PC, {0x00, 0x00}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_WRITE_PC, XPRG_ERR_OK);
  out = testutil::send(
      s, seq++,
      dwCmd(XPRG_CMD_DW_CONTINUE, {XPRG_DW_FLAG_HWBP, 0x00, 0x64}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_CONTINUE, XPRG_ERR_OK,
              statusRec(XPRG_DW_STATE_STOPPED, XPRG_DW_CAUSE_HWBP, 2));
  CHECK_EQ((int)target.pc(), 2);

  // RUN_TO sets D1 and returns cause HWBP at the target address.
  out = testutil::send(
      s, seq++,
      dwCmd(XPRG_CMD_DW_RUN_TO, {0x00, 0x00, 0x04, 0x00, 0x64}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_RUN_TO, XPRG_ERR_OK,
              statusRec(XPRG_DW_STATE_STOPPED, XPRG_DW_CAUSE_HWBP, 4));
  CHECK_EQ((int)target.pc(), 4);
}

TEST_CASE(debugwire_debug_run_wait_halt_reset_and_leave) {
  Session s = fresh();
  FakeDebugWireTarget target;
  setFlashWord(target, 0, kRjmpSelf);  // infinite tight loop
  enterConfigured(s, target, 16, 0x10);
  uint8_t seq = 0x30;

  // CONTINUE wait=0 returns immediately with state RUNNING; memory/PC/step
  // commands are rejected without wire activity while the target runs.
  std::vector<uint8_t> out =
      testutil::send(s, seq++,
                     dwCmd(XPRG_CMD_DW_CONTINUE, {0x00, 0x00, 0x00}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_CONTINUE, XPRG_ERR_OK,
              statusRec(XPRG_DW_STATE_RUNNING, XPRG_DW_CAUSE_STOP, 0));
  CHECK(target.running());
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_GET_STATUS));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_GET_STATUS, XPRG_ERR_OK,
              statusRec(XPRG_DW_STATE_RUNNING, XPRG_DW_CAUSE_STOP, 0));
  const std::vector<std::vector<uint8_t> > gated = {
      dwCmd(XPRG_CMD_DW_READ_PC),
      dwCmd(XPRG_CMD_DW_WRITE_PC, {0x00, 0x00}),
      dwCmd(XPRG_CMD_DW_STEP, {0x00}),
      dwCmd(XPRG_CMD_DW_CONTINUE, {0x00, 0x00, 0x00}),
      dwCmd(XPRG_CMD_DW_SET_HWBP, {0x00, 0x01}),
      dwCmd(XPRG_CMD_DW_GET_HWBP),
      dwCmd(XPRG_CMD_DW_EXEC_INSTR, {0x00, 0x00}),
      writeBody(XPRG_MEM_TYPE_DEBUGWIRE_REGS, 0, 0, {0x12}),
      readBody(XPRG_MEM_TYPE_DATA, 0x0100, 1),
  };
  for (const std::vector<uint8_t>& body : gated) {
    expectXprogNoActivity(s, seq++, body, body[1], XPRG_ERR_FAILED);
  }

  // WAIT_STOP with a short timeout returns state RUNNING for a looping
  // target (no protocol error) after bounded virtual-time polling.
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_WAIT_STOP, {0x00, 0x05}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_WAIT_STOP, XPRG_ERR_OK,
              statusRec(XPRG_DW_STATE_RUNNING, XPRG_DW_CAUSE_STOP, 0));

  // HALT sends BREAK and captures the target's BREAK+0x55 stop sync.
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_HALT));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_HALT, XPRG_ERR_OK,
              statusRec(XPRG_DW_STATE_STOPPED, XPRG_DW_CAUSE_STOP, 0));
  CHECK(!target.running());
  // HALT while already stopped is idempotent and pin-silent (status record).
  hosthal::clearEvents();
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_HALT));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_HALT, XPRG_ERR_OK,
              statusRec(XPRG_DW_STATE_STOPPED, XPRG_DW_CAUSE_STOP, 0));
  CHECK(!cmdtest::hasHardwareActivity());

  // Target reset (0x07) stops at PC 0 with cause RESET.
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_WRITE_PC, {0x12, 0x34}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_WRITE_PC, XPRG_ERR_OK);
  out = testutil::send(s, seq++, dwCmd(XPRG_CMD_DW_RESET));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_RESET, XPRG_ERR_OK,
              statusRec(XPRG_DW_STATE_STOPPED, XPRG_DW_CAUSE_RESET, 0));
  CHECK_EQ((int)target.pc(), 0);

  // LEAVE while running halts first, sends 0x06 and releases the pin.
  out = testutil::send(s, seq++,
                       dwCmd(XPRG_CMD_DW_CONTINUE, {0x00, 0x00, 0x00}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_CONTINUE, XPRG_ERR_OK,
              statusRec(XPRG_DW_STATE_RUNNING, XPRG_DW_CAUSE_STOP, 0));
  CHECK(target.running());
  out = testutil::send(s, seq++, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK(target.lastDisableSent());
  CHECK(!target.running());
  CHECK(dwPinReleased());
  CHECK(!target.hostDroveHighOnDw());
  CHECK(!target.vccEverDriven());
}

TEST_CASE(debugwire_debug_sreg_preserved_across_flash_writes) {
  Session s = fresh();
  FakeDebugWireTarget target;
  enterConfigured(s, target, 16, 0x10);
  uint8_t seq = 0x30;

  // Fake ADIW r30,2 really updates SREG flags: with Z=0xFFFE + 2 -> 0,
  // Z and C are set (SREG bits 1 and 0). This proves the preservation below
  // is not vacuous.
  target.setSreg(0x00);
  std::vector<uint8_t> out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_DEBUGWIRE_REGS, 0, 30, {0xFE, 0xFF}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  out = testutil::send(s, seq++,
                       dwCmd(XPRG_CMD_DW_WRITE_PC, {0x00, 0x00}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_WRITE_PC, XPRG_ERR_OK);
  out = testutil::send(s, seq++,
                       dwCmd(XPRG_CMD_DW_EXEC_INSTR, {0x96, 0x32}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_DW_EXEC_INSTR, XPRG_ERR_OK,
              statusRec(XPRG_DW_STATE_STOPPED, XPRG_DW_CAUSE_STOP, 0));
  CHECK_EQ((int)target.sreg(), 0x03);

  // Full-page flash write (page load uses ADIW r30,2) preserves SREG.
  target.setSreg(0xAB);
  std::vector<uint8_t> page(16, 0x5A);
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0040, page));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.sreg(), 0xAB);
  CHECK_EQ(target.flashPageWriteCount(), 1);

  // Partial/unaligned RMW flash write (breakpoint insert/remove path) also
  // preserves SREG (including when ADIW overflows Z).
  target.setSreg(0x80);
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0041, {0x01, 0x02, 0x03}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.sreg(), 0x80);
  // Remove/restore the original word at offset 1 via another RMW write.
  out = testutil::send(
      s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0041, {0x5A, 0x5A, 0x5A}));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.sreg(), 0x80);
}
