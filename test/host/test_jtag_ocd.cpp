/*
  test_jtag_ocd.cpp
  Classic AVR JTAG on-chip debug host tests on both frontends using the
  bit-level FakeJtagOcdTarget:
  - ENTER/LEAVE, status/cause, halt/continue/wait-stop/step/reset
  - PC read/write (16-bit word PC), CPU r0..r31, SREG/SP/SRAM data access
    preserving the rest of the CPU context
  - flash page programming/read (LPM/ELPM, SPM, partial page RMW) and
    EEPROM read/write with host-supplied register addresses, EEPM modes
    0/1/2, EEPE busy ready polling and poll timeout
  - all four hardware comparators (PSB0/PSB1/PDMSB/PDSB), data read/write/
    access modes, range mask, change-of-flow, software BREAK, single step,
    RUN_TO, GET/SET breakpoint validation and state gating
  - raw OCD register access, EXEC_INSTR, malformed/error paths, pins/VCC
    safety, boundary-scan + debug combined on one target.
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
#include "fake_jtag_ocd_target.h"

using namespace jtagtest;
using cmdtest::fresh;
using cmdtest::hasHardwareActivity;

namespace {

const uint32_t kId = (0x9702u << 12) | (0x01Fu << 1) | 1u;

std::vector<uint8_t> ocdBody(uint8_t subcmd,
                             const std::vector<uint8_t>& tail = {}) {
  std::vector<uint8_t> b = {CMD_XPROG, subcmd};
  b.insert(b.end(), tail.begin(), tail.end());
  return b;
}

void expectFrame(const std::vector<uint8_t>& out, uint8_t seq,
                 uint8_t subcmd, uint8_t status,
                 const std::vector<uint8_t>& data = {}) {
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)testutil::frameSeq(out), (int)seq);
  std::vector<uint8_t> expected = {CMD_XPROG, subcmd, status};
  expected.insert(expected.end(), data.begin(), data.end());
  CHECK_BYTES_EQ(testutil::frameBody(out), expected);
}

void sendParam(Session& s, uint8_t& seq, uint8_t param,
               const std::vector<uint8_t>& value) {
  std::vector<uint8_t> body = {CMD_XPROG, XPRG_CMD_SET_PARAM, param};
  body.insert(body.end(), value.begin(), value.end());
  std::vector<uint8_t> out = testutil::send(s, seq++, body);
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
}

void setJtagOcdParams(Session& s, uint8_t& seq) {
  sendParam(s, seq, XPRG_PARAM_JTAG_OCDR_ADDR, {0x31});
  sendParam(s, seq, XPRG_PARAM_JTAG_SREG_ADDR, {0x3F});
  sendParam(s, seq, XPRG_PARAM_JTAG_SPL_ADDR, {0x3D});
  sendParam(s, seq, XPRG_PARAM_JTAG_SPH_ADDR, {0x3E});
  sendParam(s, seq, XPRG_PARAM_JTAG_SPMCSR_ADDR, {0x37});
  sendParam(s, seq, XPRG_PARAM_JTAG_RAMPZ_ADDR, {0x3B});
  sendParam(s, seq, XPRG_PARAM_JTAG_EEPROM_REGS, {0x1F, 0x1E, 0x1C, 0x1D});
  sendParam(s, seq, XPRG_PARAM_JTAG_SPM_PC, {0x08, 0x00});
  sendParam(s, seq, XPRG_PARAM_JTAG_SPM_DELAY_MS, {0x00});
  sendParam(s, seq, XPRG_PARAM_JTAG_EEPROM_DELAY_MS, {0x00});
  sendParam(s, seq, XPRG_PARAM_JTAG_EEPROM_PAGE_SIZE, {0x00, 0x01});
  sendParam(s, seq, XPRG_PARAM_JTAG_EEPROM_MODE, {0x00});
  sendParam(s, seq, XPRG_PARAM_JTAG_EEPROM_READY_TIMEOUT_MS, {0x00, 0x00});
  sendParam(s, seq, XPRG_PARAM_JTAG_PAGESIZE, {0x00, 0x80});
}

void configureFake(FakeJtagOcdTarget& t) {
  const uint8_t eep[4] = {0x1F, 0x1E, 0x1C, 0x1D};
  t.setIoAddrConfig(0x31, 0x3F, 0x3D, 0x3E, 0x37, 0x3B, eep);
  t.setFlashPageSize(128);
  t.setIdcode(kId);
}

// Enter OCD debug mode; returns sequence next value.
void enterOcd(Session& s, uint8_t& seq, FakeJtagOcdTarget& t) {
  configureFake(t);
  t.attach();
  setModeJtag(s, seq++);
  std::vector<uint8_t> out =
      testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_VARIANT,
                                          XPRG_JTAG_VARIANT_CLASSIC));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  setJtagOcdParams(s, seq);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_ENTER));
  std::vector<uint8_t> body = testutil::frameBody(out);
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)body[0], CMD_XPROG);
  CHECK_EQ((int)body[1], XPRG_CMD_JTAG_OCD_ENTER);
  CHECK_EQ((int)body[2], XPRG_ERR_OK);
  CHECK_EQ(body.size(), (size_t)7);
  CHECK_EQ((int)body[3], XPRG_JTAG_STATE_STOPPED);
}

uint8_t statusState(const std::vector<uint8_t>& out) {
  std::vector<uint8_t> b = testutil::frameBody(out);
  CHECK(b.size() >= 4);
  return b[3];
}

void expectStatusFrame(const std::vector<uint8_t>& out, uint8_t seq,
                       uint8_t subcmd, uint8_t state, uint8_t cause,
                       uint16_t pc) {
  expectFrame(out, seq, subcmd, XPRG_ERR_OK,
              {state, cause, (uint8_t)(pc >> 8), (uint8_t)(pc & 0xFF)});
}

std::vector<uint8_t> readMemBody(uint8_t memType, uint32_t addr,
                                 uint16_t len) {
  return {CMD_XPROG, XPRG_CMD_READ_MEM, memType,
          (uint8_t)(addr >> 24), (uint8_t)(addr >> 16),
          (uint8_t)(addr >> 8), (uint8_t)addr,
          (uint8_t)(len >> 8), (uint8_t)len};
}
std::vector<uint8_t> writeMemBody(uint8_t memType, uint8_t mode,
                                  uint32_t addr,
                                  const std::vector<uint8_t>& data) {
  std::vector<uint8_t> b = {CMD_XPROG, XPRG_CMD_WRITE_MEM, memType, mode,
                            (uint8_t)(addr >> 24), (uint8_t)(addr >> 16),
                            (uint8_t)(addr >> 8), (uint8_t)addr,
                            (uint8_t)(data.size() >> 8),
                            (uint8_t)data.size()};
  b.insert(b.end(), data.begin(), data.end());
  return b;
}

std::vector<uint8_t> dbgReadMem(Session& s, uint8_t& seq, uint8_t memType,
                             uint32_t addr, uint16_t len) {
  std::vector<uint8_t> out =
      testutil::send(s, seq++, readMemBody(memType, addr, len));
  std::vector<uint8_t> body = testutil::frameBody(out);
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)body[0], CMD_XPROG);
  CHECK_EQ((int)body[1], XPRG_CMD_READ_MEM);
  CHECK_EQ((int)body[2], XPRG_ERR_OK);
  CHECK_EQ(body.size(), (size_t)(3 + len));
  return std::vector<uint8_t>(body.begin() + 3, body.end());
}

void dbgWriteMem(Session& s, uint8_t& seq, uint8_t memType, uint32_t addr,
              const std::vector<uint8_t>& data) {
  std::vector<uint8_t> out = testutil::send(
      s, seq++, writeMemBody(memType, 0, addr, data));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM,
                         XPRG_ERR_OK);
}

uint16_t opLdi(uint8_t rd, uint8_t k) {
  return (uint16_t)(0xE000u | ((uint16_t)(k & 0xF0) << 4) |
                    ((uint16_t)(rd - 16) << 4) | (k & 0x0F));
}

void expectPinsReleased() {
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TCK));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TMS));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TDI));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TDO));
}

}  // namespace

TEST_CASE(jtag_ocd_enter_status_pc_regs_sram_step_halt_continue) {
  Session s = fresh();
  FakeJtagOcdTarget t;
  t.setPc(0x0120);
  uint8_t seq = 0x10;
  enterOcd(s, seq, t);
  CHECK_EQ((int)s.jtagOcdActive, 1);
  CHECK_EQ((int)s.jtagActiveVariant, XPRG_JTAG_VARIANT_CLASSIC);
  CHECK_EQ((int)s.progMode, STK_PROGMODE_JTAG);
  CHECK(!t.running());
  CHECK_EQ((int)t.pc(), 0x0120);
  CHECK(!t.vccEverOutput());

  // GET_STATUS: force break cause, cached PC.
  std::vector<uint8_t> out =
      testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_GET_STATUS));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_GET_STATUS,
              XPRG_ERR_OK,
              {XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_FORCE, 0x01, 0x20});

  // PC read/write (word PC); writing uses 2-word JMP with no state clobber.
  t.setReg(5, 0x5A);
  t.setSreg(0xA5);
  t.setSp(0x04FF);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_WRITE_PC,
                                         {0x03, 0x00}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_WRITE_PC,
              XPRG_ERR_OK);
  CHECK_EQ((int)t.pc(), 0x0300);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_READ_PC));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_READ_PC,
              XPRG_ERR_OK, {0x03, 0x00});
  CHECK_EQ((int)t.reg(5), 0x5A);
  CHECK_EQ((int)t.sreg(), 0xA5);
  CHECK_EQ((int)t.sp(), 0x04FF);

  // CPU registers through XPRG_MEM_TYPE_JTAG_REGS; preserve PC/SREG/SP.
  for (uint8_t i = 0; i < 32; i++) t.setReg(i, (uint8_t)(0x80 + i));
  std::vector<uint8_t> regs = dbgReadMem(s, seq, XPRG_MEM_TYPE_JTAG_REGS, 0, 32);
  for (uint8_t i = 0; i < 32; i++) {
    CHECK_EQ((int)regs[i], (int)(uint8_t)(0x80 + i));
  }
  dbgWriteMem(s, seq, XPRG_MEM_TYPE_JTAG_REGS, 3, {0x11, 0x22});
  CHECK_EQ((int)t.reg(3), 0x11);
  CHECK_EQ((int)t.reg(4), 0x22);
  CHECK_EQ((int)t.reg(5), 0x85);
  CHECK_EQ((int)t.pc(), 0x0300);
  CHECK_EQ((int)t.sreg(), 0xA5);
  CHECK_EQ((int)t.sp(), 0x04FF);

  // DATA space: registers, SREG/SP I/O, SRAM; context preserved.
  t.setSram(0x0123, 0xAB);
  t.setSram(0x0200, 0x77);
  CHECK_EQ((int)dbgReadMem(s, seq, XPRG_MEM_TYPE_DATA, 0x0123, 1)[0], 0xAB);
  CHECK_EQ((int)dbgReadMem(s, seq, XPRG_MEM_TYPE_DATA, 0x0200, 1)[0], 0x77);
  CHECK_EQ((int)dbgReadMem(s, seq, XPRG_MEM_TYPE_DATA, 5, 1)[0], 0x85);
  CHECK_EQ((int)dbgReadMem(s, seq, XPRG_MEM_TYPE_DATA, 0x5F, 1)[0], 0xA5);
  CHECK_EQ((int)dbgReadMem(s, seq, XPRG_MEM_TYPE_DATA, 0x5D, 1)[0], 0xFF);
  CHECK_EQ((int)dbgReadMem(s, seq, XPRG_MEM_TYPE_DATA, 0x5E, 1)[0], 0x04);
  dbgWriteMem(s, seq, XPRG_MEM_TYPE_DATA, 5, {0x99});
  dbgWriteMem(s, seq, XPRG_MEM_TYPE_DATA, 0x0123, {0x5A});
  dbgWriteMem(s, seq, XPRG_MEM_TYPE_DATA, 0x0200, {0x12, 0x34});
  CHECK_EQ((int)t.reg(5), 0x99);
  CHECK_EQ((int)t.sram(0x0123), 0x5A);
  CHECK_EQ((int)t.sram(0x0200), 0x12);
  CHECK_EQ((int)t.sram(0x0201), 0x34);
  CHECK_EQ((int)t.sreg(), 0xA5);
  CHECK_EQ((int)t.sp(), 0x04FF);
  CHECK_EQ((int)t.pc(), 0x0300);
  CHECK_EQ((int)t.reg(3), 0x11);
  dbgWriteMem(s, seq, XPRG_MEM_TYPE_DATA, 0x5F, {0x42});
  CHECK_EQ((int)t.sreg(), 0x42);
  dbgWriteMem(s, seq, XPRG_MEM_TYPE_DATA, 0x5D, {0x10, 0x02});
  CHECK_EQ((int)t.sp(), 0x0210);
  CHECK_EQ((int)t.pc(), 0x0300);

  // EXEC_INSTR executes a 1-word opcode at the current PC and advances it.
  t.setPc(0x0400);
  const uint16_t ldi_r20 = opLdi(20, 0x5A);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_EXEC_INSTR,
                                         {(uint8_t)(ldi_r20 >> 8),
                                          (uint8_t)(ldi_r20 & 0xFF)}));
  expectStatusFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_EXEC_INSTR,
                    XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_STOP, 0x0401);
  CHECK_EQ((int)t.reg(20), 0x5A);
  CHECK_EQ((int)t.pc(), 0x0401);

  // Single step executes exactly one flash instruction using BCR.EN_STEP.
  t.setPc(0x0100);
  t.setFlashWord(0x0100, 0x0000);  // NOP
  t.setFlashWord(0x0101, 0x0000);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_STEP, {0x00}));
  expectStatusFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_STEP,
                    XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_STEP, 0x0101);

  // Continue with wait_ms=0 returns RUNNING; GET_STATUS reports running and
  // state-gated commands fail; HALT stops with FORCE cause.
  t.setPc(0x0100);
  t.setFlashWord(0x0100, 0xCFFF);  // rjmp .
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_READ_PC));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_READ_PC,
              XPRG_ERR_OK, {0x01, 0x00});
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_CONTINUE,
                                         {0x00, 0x00, 0x00}));
  expectStatusFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_CONTINUE,
                    XPRG_JTAG_STATE_RUNNING, XPRG_JTAG_CAUSE_STOP, 0x0100);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_GET_STATUS));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_GET_STATUS,
              XPRG_ERR_OK,
              {XPRG_JTAG_STATE_RUNNING, XPRG_JTAG_CAUSE_STOP, 0x01, 0x00});
  out = testutil::send(s, seq, ocdBody(XPRG_CMD_JTAG_OCD_WRITE_PC,
                                       {0x00, 0x00}));
  expectFrame(out, seq++, XPRG_CMD_JTAG_OCD_WRITE_PC, XPRG_ERR_FAILED);
  out = testutil::send(s, seq, ocdBody(XPRG_CMD_JTAG_OCD_READ_PC));
  expectFrame(out, seq++, XPRG_CMD_JTAG_OCD_READ_PC, XPRG_ERR_FAILED);
  out = testutil::send(s, seq, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP,
                                       {0, 1, 0, 0, 0, 0}));
  expectFrame(out, seq++, XPRG_CMD_JTAG_OCD_SET_HWBP, XPRG_ERR_FAILED);
  out = testutil::send(s, seq, readMemBody(XPRG_MEM_TYPE_JTAG_REGS, 0, 1));
  expectFrame(out, seq++, XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
  out = testutil::send(s, seq, ocdBody(XPRG_CMD_JTAG_OCD_WAIT_STOP,
                                       {0x00, 0x01}));
  expectFrame(out, seq++, XPRG_CMD_JTAG_OCD_WAIT_STOP, XPRG_ERR_OK,
              {XPRG_JTAG_STATE_RUNNING, XPRG_JTAG_CAUSE_STOP, 0x01, 0x00});
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_HALT));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_HALT, XPRG_ERR_OK,
              {XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_FORCE, 0x01, 0x00});
  CHECK(!t.running());

  // Raw OCD register access (read BCR, write/read PSB0).
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_WRITE_OCD_REG,
                                         {0x00, 0x12, 0x34}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_WRITE_OCD_REG,
              XPRG_ERR_OK);
  CHECK_EQ((int)t.ocdReg(0), 0x1234);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_READ_OCD_REG,
                                         {0x00}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_READ_OCD_REG,
              XPRG_ERR_OK, {0x12, 0x34});
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_READ_OCD_REG,
                                         {0x10}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_READ_OCD_REG,
              XPRG_ERR_ILLEGAL_PARAM);
}

TEST_CASE(jtag_ocd_breakpoints_program_data_range_flow_soft_run_to) {
  Session s = fresh();
  FakeJtagOcdTarget t;
  uint8_t seq = 0x20;
  enterOcd(s, seq, t);
  for (uint16_t a = 0x100; a < 0x120; a++) t.setFlashWord(a, 0x0000);
  t.setPc(0x100);
  // All four comparators as program breakpoints, one hit at a time.
  const uint16_t addrs[4] = {0x102, 0x103, 0x104, 0x105};
  const uint8_t bsrBit[4] = {0x20, 0x10, 0x04, 0x08};
  for (uint8_t slot = 0; slot < 4; slot++) {
    std::vector<uint8_t> bp = {slot, XPRG_JTAG_BP_MODE_PROGRAM,
                               (uint8_t)(addrs[slot] >> 8),
                               (uint8_t)(addrs[slot] & 0xFF), 0, 0};
    std::vector<uint8_t> out =
        testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP, bp));
    expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
                XPRG_ERR_OK);
    out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_GET_HWBP,
                                           {slot}));
    expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_GET_HWBP,
                XPRG_ERR_OK,
                {XPRG_JTAG_BP_MODE_PROGRAM, (uint8_t)(addrs[slot] >> 8),
                 (uint8_t)(addrs[slot] & 0xFF), 0, 0});
    t.setPc(0x100);
    out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_CONTINUE,
                                           {0x00, 0x00, 0x05}));
    expectStatusFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_CONTINUE,
                      XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_HWBP,
                      addrs[slot]);
    CHECK((t.bsr() & bsrBit[slot]) != 0);
    // Clearing the slot stops matching.
    bp[1] = XPRG_JTAG_BP_MODE_OFF;
    out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP, bp));
    expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
                XPRG_ERR_OK);
  }

  // Four simultaneous program breakpoints: earliest address wins.
  for (uint8_t slot = 0; slot < 4; slot++) {
    std::vector<uint8_t> bp = {slot, XPRG_JTAG_BP_MODE_PROGRAM,
                               (uint8_t)(addrs[slot] >> 8),
                               (uint8_t)(addrs[slot] & 0xFF), 0, 0};
    std::vector<uint8_t> out =
        testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP, bp));
    expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
                XPRG_ERR_OK);
  }
  t.setPc(0x100);
  std::vector<uint8_t> out =
      testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_CONTINUE,
                                       {0x00, 0x00, 0x05}));
  expectStatusFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_CONTINUE,
                    XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_HWBP, 0x102);
  for (uint8_t slot = 0; slot < 4; slot++) {
    std::vector<uint8_t> bp = {slot, XPRG_JTAG_BP_MODE_OFF, 0, 0, 0, 0};
    out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP, bp));
    expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
                XPRG_ERR_OK);
  }

  // Range mask uses PDMSB as mask for PDSB (mode PROGRAM_RANGE); slot 2 and
  // slot 3 range are mutually exclusive.
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP,
                                         {2, XPRG_JTAG_BP_MODE_PROGRAM,
                                          0x01, 0x00, 0, 0}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
              XPRG_ERR_OK);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP,
                                         {3, XPRG_JTAG_BP_MODE_PROGRAM_RANGE,
                                          0x01, 0x00, 0x00, 0x0F}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
              XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP,
                                         {2, XPRG_JTAG_BP_MODE_OFF, 0, 0, 0, 0}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
              XPRG_ERR_OK);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP,
                                         {3, XPRG_JTAG_BP_MODE_PROGRAM_RANGE,
                                          0x01, 0x00, 0x00, 0x0F}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
              XPRG_ERR_OK);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_GET_HWBP, {3}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_GET_HWBP,
              XPRG_ERR_OK,
              {XPRG_JTAG_BP_MODE_PROGRAM_RANGE, 0x01, 0x00, 0x00, 0x0F});
  t.setPc(0x100);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_CONTINUE,
                                         {0x00, 0x00, 0x05}));
  expectStatusFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_CONTINUE,
                    XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_HWBP, 0x100);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP,
                                         {3, XPRG_JTAG_BP_MODE_OFF, 0, 0, 0, 0}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
              XPRG_ERR_OK);

  // Data breakpoints: build a program that stores 0x5A to SRAM 0x0123:
  //   ldi r16,0x5A ; ldi r27,0x01 ; ldi r26,0x23 ; st X,r16 ; nop
  const uint16_t prog[] = {opLdi(16, 0x5A), opLdi(27, 0x01), opLdi(26, 0x23),
                           0x930C, 0x0000, 0xCFFF};
  for (uint16_t i = 0; i < 6; i++) t.setFlashWord((uint16_t)(0x200 + i), prog[i]);
  // Write-only comparator on PDSB (mode DATA_WRITE) stops after ST at 0x204.
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP,
                                         {3, XPRG_JTAG_BP_MODE_DATA_WRITE,
                                          0x01, 0x23, 0, 0}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
              XPRG_ERR_OK);
  t.setPc(0x200);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_CONTINUE,
                                         {0x00, 0x00, 0x05}));
  expectStatusFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_CONTINUE,
                    XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_HWBP, 0x204);
  CHECK((t.bsr() & 0x08) != 0);
  CHECK_EQ((int)t.sram(0x0123), 0x5A);
  // Read-only comparator does not fire on a write access; it times out
  // RUNNING and HALT stops the loop.
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP,
                                         {3, XPRG_JTAG_BP_MODE_OFF, 0, 0, 0, 0}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
              XPRG_ERR_OK);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP,
                                         {2, XPRG_JTAG_BP_MODE_DATA_READ,
                                          0x01, 0x23, 0, 0}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
              XPRG_ERR_OK);
  t.setPc(0x200);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_READ_PC));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_READ_PC,
              XPRG_ERR_OK, {0x02, 0x00});
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_CONTINUE,
                                         {0x00, 0x00, 0x05}));
  expectStatusFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_CONTINUE,
                    XPRG_JTAG_STATE_RUNNING, XPRG_JTAG_CAUSE_STOP, 0x200);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_HALT));
  CHECK_EQ((int)statusState(out), (int)XPRG_JTAG_STATE_STOPPED);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP,
                                         {2, XPRG_JTAG_BP_MODE_OFF, 0, 0, 0, 0}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
              XPRG_ERR_OK);
  // Read/access range comparator on PDSB with PDMSB mask (matches 0x120..0x12F).
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP,
                                         {3, XPRG_JTAG_BP_MODE_DATA_ACCESS_RANGE,
                                          0x01, 0x20, 0x00, 0x0F}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
              XPRG_ERR_OK);
  t.setPc(0x200);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_CONTINUE,
                                         {0x00, 0x00, 0x05}));
  expectStatusFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_CONTINUE,
                    XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_HWBP, 0x204);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP,
                                         {3, XPRG_JTAG_BP_MODE_OFF, 0, 0, 0, 0}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
              XPRG_ERR_OK);

  // Software BREAK opcode stops with PC at the BREAK word and SW_BREAK cause.
  t.setFlashWord(0x300, 0x9598);
  t.setPc(0x300);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_CONTINUE,
                                         {0x00, 0x00, 0x05}));
  expectStatusFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_CONTINUE,
                    XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_SW_BREAK, 0x300);
  CHECK((t.bsr() & 0x01) != 0);

  // Change-of-program-flow break.
  t.setFlashWord(0x400, 0xCFFF);  // rjmp .
  t.setPc(0x400);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_CONTINUE,
                                         {XPRG_JTAG_FLAG_FLOW, 0x00, 0x05}));
  expectStatusFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_CONTINUE,
                    XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_FLOW, 0x400);
  CHECK((t.bsr() & 0x40) != 0);

  // RUN_TO borrows a free comparator and restores the persistent BCR config.
  for (uint16_t a = 0x500; a < 0x520; a++) t.setFlashWord(a, 0x0000);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP,
                                         {0, XPRG_JTAG_BP_MODE_PROGRAM,
                                          0x05, 0x10, 0, 0}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
              XPRG_ERR_OK);
  t.setPc(0x500);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_RUN_TO,
                                         {0x00, 0x05, 0x03, 0x00, 0x05}));
  expectStatusFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_RUN_TO,
                    XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_HWBP, 0x503);
  CHECK((t.bcr() & 0x0800) != 0);  // persistent PSB0 still armed / restored
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_GET_HWBP, {1}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_GET_HWBP,
              XPRG_ERR_OK, {XPRG_JTAG_BP_MODE_OFF, 0, 0, 0, 0});
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP,
                                         {0, XPRG_JTAG_BP_MODE_OFF, 0, 0, 0, 0}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
              XPRG_ERR_OK);
  // All four comparators busy -> RUN_TO fails without starting.
  for (uint8_t slot = 0; slot < 4; slot++) {
    std::vector<uint8_t> bp = {slot, XPRG_JTAG_BP_MODE_PROGRAM,
                               0x06, (uint8_t)(slot + 1), 0, 0};
    out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP, bp));
    expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
                XPRG_ERR_OK);
  }
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_RUN_TO,
                                         {0x00, 0x05, 0x03, 0x00, 0x05}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_RUN_TO,
              XPRG_ERR_FAILED);
  CHECK(!t.running());
  for (uint8_t slot = 0; slot < 4; slot++) {
    std::vector<uint8_t> bp = {slot, XPRG_JTAG_BP_MODE_OFF, 0, 0, 0, 0};
    out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP, bp));
    expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
                XPRG_ERR_OK);
  }

  // Breakpoint parameter validation.
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP,
                                         {0, XPRG_JTAG_BP_MODE_DATA_WRITE,
                                          0, 1, 0, 0}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
              XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP,
                                         {0, XPRG_JTAG_BP_MODE_PROGRAM,
                                          0, 1, 0, 1}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
              XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP,
                                         {4, XPRG_JTAG_BP_MODE_PROGRAM,
                                          0, 1, 0, 0}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
              XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP,
                                         {0, XPRG_JTAG_BP_MODE_PROGRAM}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
              XPRG_ERR_FAILED);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_GET_HWBP, {1}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_GET_HWBP,
              XPRG_ERR_OK, {XPRG_JTAG_BP_MODE_OFF, 0, 0, 0, 0});
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_GET_HWBP, {4}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_GET_HWBP,
              XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_GET_HWBP));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_GET_HWBP,
              XPRG_ERR_FAILED);
}

TEST_CASE(jtag_ocd_flash_eeprom_reset_leave_combined_boundary) {
  Session s = fresh();
  FakeJtagOcdTarget t;
  uint8_t seq = 0x30;
  enterOcd(s, seq, t);

  // Flash page write/read (full page + partial RMW) and >64 KiB RAMPZ/ELPM.
  std::vector<uint8_t> page(128, 0);
  for (uint16_t i = 0; i < 128; i++) page[i] = (uint8_t)((i * 11u + 7u) & 0xFF);
  dbgWriteMem(s, seq, XPRG_MEM_TYPE_APPL, 0x0080, page);
  for (uint16_t i = 0; i < 128; i++) {
    CHECK_EQ((int)t.flashByte((uint32_t)0x80 + i), (int)page[i]);
  }
  std::vector<uint8_t> rd = dbgReadMem(s, seq, XPRG_MEM_TYPE_APPL, 0x0080, 128);
  CHECK_BYTES_EQ(rd, page);
  // Partial write at offset 16..19 preserves the rest of the page via RMW.
  dbgWriteMem(s, seq, XPRG_MEM_TYPE_APPL, 0x0080 + 16, {1, 2, 3, 4});
  for (uint16_t i = 0; i < 128; i++) {
    const uint8_t want = (i >= 16 && i < 20) ? (uint8_t)(i - 15) : page[i];
    CHECK_EQ((int)t.flashByte((uint32_t)0x80 + i), (int)want);
  }
  // High flash page uses RAMPZ:Z with ELPM/SPM.
  std::vector<uint8_t> high(128, 0);
  for (uint16_t i = 0; i < 128; i++) high[i] = (uint8_t)(0xA0 ^ (i & 0x7F));
  dbgWriteMem(s, seq, XPRG_MEM_TYPE_APPL, 0x10000, high);
  for (uint16_t i = 0; i < 128; i++) {
    CHECK_EQ((int)t.flashByte(0x10000u + i), (int)high[i]);
  }
  rd = dbgReadMem(s, seq, XPRG_MEM_TYPE_APPL, 0x10000, 32);
  CHECK_BYTES_EQ(rd, std::vector<uint8_t>(high.begin(), high.begin() + 32));

  // EEPROM read/write with host-supplied EEARH/EEARL/EECR/EEDR.
  t.setEeprom(0x010, 0x12);
  t.setEeprom(0x011, 0x34);
  rd = dbgReadMem(s, seq, XPRG_MEM_TYPE_EEPROM, 0x010, 2);
  CHECK_EQ((int)rd[0], 0x12);
  CHECK_EQ((int)rd[1], 0x34);
  dbgWriteMem(s, seq, XPRG_MEM_TYPE_EEPROM, 0x010, {0xDE, 0xAD, 0xBE, 0xEF});
  CHECK_EQ((int)t.eeprom(0x010), 0xDE);
  CHECK_EQ((int)t.eeprom(0x013), 0xEF);
  rd = dbgReadMem(s, seq, XPRG_MEM_TYPE_EEPROM, 0x010, 4);
  CHECK_BYTES_EQ(rd, (std::vector<uint8_t>{0xDE, 0xAD, 0xBE, 0xEF}));
  // EEPROM page-size grouping: partial/unaligned/cross-page write chunks
  // preserve all bytes (classic CPU EEPROM is byte-granular; no RMW needed).
  sendParam(s, seq, XPRG_PARAM_JTAG_EEPROM_PAGE_SIZE, {0x00, 0x04});
  dbgWriteMem(s, seq, XPRG_MEM_TYPE_EEPROM, 0x012,
               {0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6});
  CHECK_EQ((int)t.eeprom(0x010), 0xDE);
  CHECK_EQ((int)t.eeprom(0x011), 0xAD);
  CHECK_EQ((int)t.eeprom(0x012), 0xA1);
  CHECK_EQ((int)t.eeprom(0x013), 0xA2);
  CHECK_EQ((int)t.eeprom(0x017), 0xA6);
  rd = dbgReadMem(s, seq, XPRG_MEM_TYPE_EEPROM, 0x010, 8);
  CHECK_BYTES_EQ(rd, (std::vector<uint8_t>{0xDE, 0xAD, 0xA1, 0xA2,
                                           0xA3, 0xA4, 0xA5, 0xA6}));
  sendParam(s, seq, XPRG_PARAM_JTAG_EEPROM_PAGE_SIZE, {0x00, 0x01});

  // CPU context preserved across flash/EEPROM/debug accesses.
  t.setPc(0x0300);
  t.setReg(0, 0x11);
  t.setReg(30, 0xAA);
  t.setReg(31, 0x55);
  t.setSreg(0x96);
  t.setSp(0x0456);
  (void)dbgReadMem(s, seq, XPRG_MEM_TYPE_APPL, 0x0080, 8);
  (void)dbgReadMem(s, seq, XPRG_MEM_TYPE_EEPROM, 0x010, 2);
  CHECK_EQ((int)t.pc(), 0x0300);
  CHECK_EQ((int)t.reg(0), 0x11);
  CHECK_EQ((int)t.reg(30), 0xAA);
  CHECK_EQ((int)t.reg(31), 0x55);
  CHECK_EQ((int)t.sreg(), 0x96);
  CHECK_EQ((int)t.sp(), 0x0456);

  // RESET stops at the reset vector (PSB0=0 temporary) and restores host
  // breakpoint configuration.
  std::vector<uint8_t> bp = {0, XPRG_JTAG_BP_MODE_PROGRAM, 0x02, 0x00, 0, 0};
  std::vector<uint8_t> out =
      testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP, bp));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
              XPRG_ERR_OK);
  t.setPc(0x0345);
  t.setFlashWord(0, 0x0000);
  t.setFlashWord(1, 0x0000);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_RESET));
  expectStatusFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_RESET,
                    XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_RESET, 0x0000);
  CHECK_EQ((int)t.pc(), 0);
  CHECK_EQ((int)t.ocdReg(0), 0x0200);
  CHECK((t.bcr() & 0x0800) != 0);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_SET_HWBP,
                                         {0, XPRG_JTAG_BP_MODE_OFF, 0, 0, 0, 0}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_SET_HWBP,
              XPRG_ERR_OK);

  // Error paths: flash write without SPMCSR/SPM_PC, crossing page boundary,
  // invalid page size, invalid mem type, EEPROM without registers.
  Session bad = fresh();
  FakeJtagOcdTarget bt;
  bt.setPc(0x0100);
  configureFake(bt);
  // Unknown Atmel IDCODE: no built-in table row is applied, so these cases
  // exercise the legacy unconfigured/host-parameter error paths.
  bt.setIdcode((0x9601u << 12) | (0x01Fu << 1) | 1u);
  bt.attach();
  setModeJtag(bad, 0x40);
  out = testutil::send(bad, 0x41, param8Body(XPRG_PARAM_JTAG_VARIANT,
                                             XPRG_JTAG_VARIANT_CLASSIC));
  xprogtest::expectXprog(out, 0x41, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(bad, 0x42, ocdBody(XPRG_CMD_JTAG_OCD_ENTER));
  expectFrame(out, 0x42, XPRG_CMD_JTAG_OCD_ENTER, XPRG_ERR_OK,
              {XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_FORCE, 0x01, 0x00});
  // DBG memory without OCDR configured fails.
  out = testutil::send(bad, 0x43, readMemBody(XPRG_MEM_TYPE_APPL, 0, 1));
  expectFrame(out, 0x43, XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
  // Configure OCDR but not SPMCSR/SPM_PC: flash read works, write fails.
  out = testutil::send(bad, 0x44, param8Body(XPRG_PARAM_JTAG_OCDR_ADDR, 0x31));
  xprogtest::expectXprog(out, 0x44, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(bad, 0x45, readMemBody(XPRG_MEM_TYPE_APPL, 0x10, 2));
  xprogtest::expectXprog(out, 0x45, XPRG_CMD_READ_MEM, XPRG_ERR_OK,
                         {0xFF, 0xFF});
  out = testutil::send(bad, 0x46, writeMemBody(XPRG_MEM_TYPE_APPL, 0, 0,
                                               std::vector<uint8_t>(2, 0)));
  expectFrame(out, 0x46, XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  // EEPROM without EEPROM_REGS fails.
  out = testutil::send(bad, 0x47, readMemBody(XPRG_MEM_TYPE_EEPROM, 0, 1));
  expectFrame(out, 0x47, XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
  // Unsupported memory types during debug (fuse/lock) are rejected.
  out = testutil::send(bad, 0x48, readMemBody(XPRG_MEM_TYPE_FUSE, 0, 1));
  expectFrame(out, 0x48, XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
  out = testutil::send(bad, 0x49, readMemBody(XPRG_MEM_TYPE_JTAG_REGS, 30, 4));
  expectFrame(out, 0x49, XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
  out = testutil::send(bad, 0x4A, ocdBody(XPRG_CMD_JTAG_OCD_GET_STATUS, {0}));
  expectFrame(out, 0x4A, XPRG_CMD_JTAG_OCD_GET_STATUS, XPRG_ERR_FAILED);
  out = testutil::send(bad, 0x4B, ocdBody(XPRG_CMD_JTAG_OCD_CONTINUE,
                                          {0x80, 0, 0}));
  expectFrame(out, 0x4B, XPRG_CMD_JTAG_OCD_CONTINUE,
              XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(bad, 0x4C, ocdBody(XPRG_CMD_JTAG_OCD_CONTINUE,
                                          {0x00, 0xEA, 0x61}));
  expectFrame(out, 0x4C, XPRG_CMD_JTAG_OCD_CONTINUE, XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(bad, 0x4D, ocdBody(XPRG_CMD_JTAG_OCD_WRITE_PC,
                                          {0, 0, 0}));
  expectFrame(out, 0x4D, XPRG_CMD_JTAG_OCD_WRITE_PC, XPRG_ERR_FAILED);
  // Flash page crossing rejected before any SPM/config side effect.
  setJtagOcdParams(bad, seq);
  // Restore sequence number unique for bad session; use seq variable safely.
  seq = 0x50;
  out = testutil::send(bad, seq++, writeMemBody(XPRG_MEM_TYPE_APPL, 0, 0x7E,
                                               std::vector<uint8_t>(4, 0)));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  // Reset page size to 1 (invalid for flash page writes).
  out = testutil::send(bad, seq++, param16Body(XPRG_PARAM_JTAG_PAGESIZE, 1));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  out = testutil::send(bad, seq++, writeMemBody(XPRG_MEM_TYPE_APPL, 0, 0,
                                               std::vector<uint8_t>(2, 0)));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  // Leave clears breakpoints, disables OCDR, resumes target, releases pins.
  t.attach();  // re-select valid target after the error-path target above
  t.setPc(0x0200);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_LEAVE));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_LEAVE, XPRG_ERR_OK);
  CHECK(t.running());
  CHECK_EQ((int)t.bcr(), 0);
  CHECK_EQ((int)(t.ocdReg(0xD) & 0x8000), 0);
  CHECK_EQ((int)s.jtagOcdActive, 0);
  CHECK_EQ((int)s.progMode, STK_PROGMODE_NONE);
  expectPinsReleased();
  CHECK(!t.vccEverOutput());
  hosthal::clearEvents();
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_LEAVE));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_LEAVE, XPRG_ERR_OK);
  CHECK(!hasHardwareActivity());

  // LEAVE while running still ends with the target running and pins released.
  FakeJtagOcdTarget t2;
  t2.setPc(0x100);
  t2.setFlashWord(0x100, 0xCFFF);
  uint8_t seq2 = 0x60;
  enterOcd(s, seq2, t2);
  out = testutil::send(s, seq2++, ocdBody(XPRG_CMD_JTAG_OCD_CONTINUE,
                                          {0x00, 0x00, 0x00}));
  expectStatusFrame(out, (uint8_t)(seq2 - 1), XPRG_CMD_JTAG_OCD_CONTINUE,
                    XPRG_JTAG_STATE_RUNNING, XPRG_JTAG_CAUSE_STOP, 0x100);
  // XPROG LEAVE_PROGMODE routes to clean OCD leave.
  out = testutil::send(s, seq2++, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  xprogtest::expectXprog(out, (uint8_t)(seq2 - 1), XPRG_CMD_LEAVE_PROGMODE,
                         XPRG_ERR_OK);
  CHECK(t2.running());
  CHECK_EQ((int)t2.bcr(), 0);
  expectPinsReleased();
  CHECK(!t2.vccEverOutput());

  // Boundary scan and OCD can share one target sequentially (same pins,
  // boundary-scan session leaves cleanly before debug attach).
  FakeJtagOcdTarget t3;
  t3.setPc(0x0100);
  t3.setBoundaryBits(64);
  t3.setBoundaryInputBit(3, true);
  t3.attach();
  setModeJtag(s, 0x70);
  out = testutil::send(s, 0x71, param16Body(XPRG_PARAM_JTAG_BSDL_BSR_LEN, 64));
  xprogtest::expectXprog(out, 0x71, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(s, 0x72, ocdBody(XPRG_CMD_JTAG_BS_ENTER));
  expectFrame(out, 0x72, XPRG_CMD_JTAG_BS_ENTER, XPRG_ERR_OK);
  out = testutil::send(s, 0x73, ocdBody(XPRG_CMD_JTAG_BS_LEAVE));
  expectFrame(out, 0x73, XPRG_CMD_JTAG_BS_LEAVE, XPRG_ERR_OK);
  uint8_t seq3 = 0x74;
  enterOcd(s, seq3, t3);
  out = testutil::send(s, seq3++, ocdBody(XPRG_CMD_JTAG_OCD_READ_PC));
  expectFrame(out, (uint8_t)(seq3 - 1), XPRG_CMD_JTAG_OCD_READ_PC,
              XPRG_ERR_OK, {0x01, 0x00});
  out = testutil::send(s, seq3++, ocdBody(XPRG_CMD_JTAG_OCD_LEAVE));
  expectFrame(out, (uint8_t)(seq3 - 1), XPRG_CMD_JTAG_OCD_LEAVE, XPRG_ERR_OK);
  CHECK(t3.running());
  expectPinsReleased();
}

TEST_CASE(jtag_ocd_eeprom_modes_ready_polling_and_timeout) {
  Session s = fresh();
  FakeJtagOcdTarget t;
  uint8_t seq = 0x20;
  enterOcd(s, seq, t);

  // Enable EEPE ready polling: 1 ms poll interval, 20 ms timeout, EEPM=0.
  sendParam(s, seq, XPRG_PARAM_JTAG_EEPROM_DELAY_MS, {0x01});
  sendParam(s, seq, XPRG_PARAM_JTAG_EEPROM_READY_TIMEOUT_MS, {0x00, 0x14});
  sendParam(s, seq, XPRG_PARAM_JTAG_EEPROM_MODE, {0x00});

  // Target stays busy for three EECR reads then becomes ready: the write
  // polls EECR, waits between polls, and completes without error. One 1 ms
  // post-trigger settle delay plus three 1 ms poll delays are issued.
  t.setEepromBusyPolls(3);
  hosthal::clearEvents();
  dbgWriteMem(s, seq, XPRG_MEM_TYPE_EEPROM, 0x020, {0x5A});
  CHECK_EQ((int)t.eeprom(0x020), 0x5A);
  CHECK_EQ((int)t.lastEepromMode(), 0x00);
  CHECK_EQ((int)t.eepromProgramCount(), 1);
  CHECK_EQ((int)t.eepromBusyPollsSeen(), 3);
  CHECK(!t.eepromBusy());
  CHECK_EQ(xprogtest::countMs(1), 4);

  // EEPM=1 (erase only): the byte becomes erased (0xFF).
  sendParam(s, seq, XPRG_PARAM_JTAG_EEPROM_MODE, {0x01});
  t.setEepromBusyPolls(0);
  t.setEeprom(0x021, 0x33);
  dbgWriteMem(s, seq, XPRG_MEM_TYPE_EEPROM, 0x021, {0x00});
  CHECK_EQ((int)t.eeprom(0x021), 0xFF);
  CHECK_EQ((int)t.lastEepromMode(), 0x01);

  // EEPM=2 (write only): NOR-style AND with existing contents (no erase).
  sendParam(s, seq, XPRG_PARAM_JTAG_EEPROM_MODE, {0x02});
  t.setEeprom(0x022, 0x0F);
  dbgWriteMem(s, seq, XPRG_MEM_TYPE_EEPROM, 0x022, {0xF0});
  CHECK_EQ((int)t.eeprom(0x022), 0x00);
  CHECK_EQ((int)t.lastEepromMode(), 0x02);

  // EEPM=0 (erase+write) restores the byte normally.
  sendParam(s, seq, XPRG_PARAM_JTAG_EEPROM_MODE, {0x00});
  dbgWriteMem(s, seq, XPRG_MEM_TYPE_EEPROM, 0x022, {0xAA});
  CHECK_EQ((int)t.eeprom(0x022), 0xAA);

  // Stuck EEPE busy: poll timeout returns XPRG_ERR_TIMEOUT for both write
  // and read, spending the configured 5 ms poll window.
  sendParam(s, seq, XPRG_PARAM_JTAG_EEPROM_READY_TIMEOUT_MS, {0x00, 0x05});
  t.setEepromStuckBusy(true);
  hosthal::clearEvents();
  const int busyReadsBeforeTimeout = t.eepromBusyPollsSeen();
  std::vector<uint8_t> out = testutil::send(
      s, seq++, writeMemBody(XPRG_MEM_TYPE_EEPROM, 0, 0x023, {0x77}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM,
              XPRG_ERR_TIMEOUT);
  CHECK(t.eepromBusy());
  CHECK(t.eepromBusyPollsSeen() > busyReadsBeforeTimeout);
  CHECK(xprogtest::countMs(1) >= 2);

  hosthal::clearEvents();
  const int busyReadsBeforeRead = t.eepromBusyPollsSeen();
  out = testutil::send(s, seq++, readMemBody(XPRG_MEM_TYPE_EEPROM, 0x020, 1));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_READ_MEM, XPRG_ERR_TIMEOUT);
  CHECK(t.eepromBusy());
  CHECK(t.eepromBusyPollsSeen() > busyReadsBeforeRead);
  CHECK(xprogtest::countMs(1) >= 2);

  // Release the stuck-busy latch with polling enabled: the first read sees
  // busy and clears it, the next sees ready (one 1 ms poll delay).
  t.setEepromStuckBusy(false);
  sendParam(s, seq, XPRG_PARAM_JTAG_EEPROM_READY_TIMEOUT_MS, {0x00, 0x14});
  hosthal::clearEvents();
  const int busyReadsBefore = t.eepromBusyPollsSeen();
  std::vector<uint8_t> rd =
      dbgReadMem(s, seq, XPRG_MEM_TYPE_EEPROM, 0x020, 1);
  CHECK_EQ((int)rd[0], 0x5A);
  CHECK(!t.eepromBusy());
  CHECK(t.eepromBusyPollsSeen() > busyReadsBefore);
  CHECK_EQ(xprogtest::countMs(1), 1);

  // Timeout = 0 disables ready polling: with the settle delay set to 0 the
  // host spends no delays and never reads EECR for EEPE (delay-only policy).
  sendParam(s, seq, XPRG_PARAM_JTAG_EEPROM_READY_TIMEOUT_MS, {0x00, 0x00});
  sendParam(s, seq, XPRG_PARAM_JTAG_EEPROM_DELAY_MS, {0x00});
  t.setEepromBusyPolls(0);
  hosthal::clearEvents();
  const int busyReadsBeforeDelayOnly = t.eepromBusyPollsSeen();
  const int progsBefore = t.eepromProgramCount();
  dbgWriteMem(s, seq, XPRG_MEM_TYPE_EEPROM, 0x024, {0x99});
  CHECK_EQ((int)t.eeprom(0x024), 0x99);
  CHECK_EQ((int)t.eepromProgramCount(), progsBefore + 1);
  CHECK_EQ((int)t.eepromBusyPollsSeen(), busyReadsBeforeDelayOnly);
  CHECK_EQ(xprogtest::countMs(1), 0);
}

TEST_CASE(jtag_ocd_enter_validation_and_activity_gating) {
  // Commands before ENTER fail without pins; ENTER requires classic variant
  // and an Atmel IDCODE, and malformed requests are rejected.
  Session s = fresh();
  setModeJtag(s, 0x10);
  uint8_t seq = 0x20;
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_GET_STATUS));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_GET_STATUS,
              XPRG_ERR_FAILED);
  CHECK(!hasHardwareActivity());
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_HALT));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_HALT, XPRG_ERR_FAILED);
  CHECK(!hasHardwareActivity());
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_LEAVE));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_LEAVE, XPRG_ERR_OK);
  CHECK(!hasHardwareActivity());

  // ENTER with XMEGA variant fails before pins.
  FakeJtagOcdTarget badTarget;
  badTarget.setIdcode(kId);
  badTarget.attach();
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_ENTER));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_ENTER,
              XPRG_ERR_FAILED);
  CHECK(!hasHardwareActivity());
  CHECK(!badTarget.vccEverOutput());

  // Classic variant with non-Atmel IDCODE fails and releases pins.
  FakeJtagOcdTarget badId;
  badId.setIdcode((0x1234u << 12) | (0x01Fu << 1));
  badId.attach();
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_VARIANT,
                                            XPRG_JTAG_VARIANT_CLASSIC));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  out = testutil::send(s, seq++, ocdBody(XPRG_CMD_JTAG_OCD_ENTER));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_OCD_ENTER,
              XPRG_ERR_FAILED);
  CHECK_EQ((int)s.jtagOcdActive, 0);
  CHECK_EQ((int)s.progMode, STK_PROGMODE_NONE);
  expectPinsReleased();
  CHECK(!badId.vccEverOutput());

  // Malformed parameter updates rejected with ILLEGAL_PARAM.
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_OCDR_ADDR, 0x40));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_SREG_ADDR, 0x00));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_EEPROM_MODE, 3));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(s, seq++, param16Body(
                                 XPRG_PARAM_JTAG_EEPROM_PAGE_SIZE, 3));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(s, seq++, param16Body(
                                 XPRG_PARAM_JTAG_EEPROM_READY_TIMEOUT_MS,
                                 60001));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(s, seq++, param8Body(
                                 XPRG_PARAM_JTAG_EEPROM_DELAY_MS, 51));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_ILLEGAL_PARAM);
  // SET_PARAM truncated/extra lengths.
  out = testutil::send(s, seq++, {CMD_XPROG, XPRG_CMD_SET_PARAM,
                                  XPRG_PARAM_JTAG_OCDR_ADDR, 0x31, 0x00});
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_FAILED);
}
