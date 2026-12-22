/*
  test_jtag_boundary.cpp
  Classic AVR IEEE 1149.1 boundary-scan host tests on both frontends:
  IDCODE/BYPASS, SAMPLE/PRELOAD, EXTEST pin capture/drive, AVR_RESET,
  raw IR/DR scans, host-supplied BSDL metadata (IR length, BSR length,
  instruction opcodes, USERCODE), built-in ATmega128/ATmega16 table,
  multi-device chains with target at each TDO position, validation and
  error paths before pin activity, pin/VCC safety and clean LEAVE.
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
#include "targets/jtag_bsdl.h"

using namespace jtagtest;
using cmdtest::fresh;
using cmdtest::hasHardwareActivity;

namespace {

const uint32_t kAtmega128Id = (0x9702u << 12) | (0x01Fu << 1) | 1u;
const uint32_t kAtmega16Id = (0x9403u << 12) | (0x01Fu << 1) | 1u;
uint32_t nonAtmelId(int i) {
  return ((0x2000u + (uint32_t)i) << 12) | (0x123u << 1) | 1u;
}

std::vector<uint8_t> frameBytes(uint16_t bits) {
  const uint16_t n = (uint16_t)((bits + 7u) / 8u);
  return std::vector<uint8_t>(n, 0);
}

void packBits(const std::vector<uint8_t>& bitsVal,
              std::vector<uint8_t>& bytes) {
  bytes.assign((bitsVal.size() + 7u) / 8u, 0);
  for (size_t i = 0; i < bitsVal.size(); i++) {
    if (bitsVal[i]) bytes[i >> 3] |= (uint8_t)(1u << (i & 7u));
  }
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

std::vector<uint8_t> bsBody(uint8_t subcmd,
                            const std::vector<uint8_t>& tail = {}) {
  std::vector<uint8_t> b = {CMD_XPROG, subcmd};
  b.insert(b.end(), tail.begin(), tail.end());
  return b;
}

std::vector<uint8_t> scanDrBody(uint16_t bits,
                                const std::vector<uint8_t>& tdi) {
  std::vector<uint8_t> tail = {(uint8_t)(bits >> 8), (uint8_t)(bits & 0xFF)};
  tail.insert(tail.end(), tdi.begin(), tdi.end());
  return bsBody(XPRG_CMD_JTAG_BS_SCAN_DR, tail);
}

void setBsParams(Session& s, uint8_t& seq, uint8_t irBits, uint16_t bsrBits,
                 uint8_t part) {
  std::vector<uint8_t> out =
      testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_BSDL_IR_LEN, irBits));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  out = testutil::send(s, seq++, param16Body(XPRG_PARAM_JTAG_BSDL_BSR_LEN,
                                             bsrBits));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_BSDL_PART, part));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
}

void setBsOpcode(Session& s, uint8_t& seq, uint8_t cls, uint32_t opcode) {
  std::vector<uint8_t> body = {CMD_XPROG, XPRG_CMD_SET_PARAM,
                               XPRG_PARAM_JTAG_BSDL_OPCODE, cls,
                               (uint8_t)(opcode >> 24),
                               (uint8_t)(opcode >> 16),
                               (uint8_t)(opcode >> 8),
                               (uint8_t)opcode};
  std::vector<uint8_t> out = testutil::send(s, seq++, body);
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
}

void expectPinsReleased() {
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TCK));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TMS));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TDI));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TDO));
}

}  // namespace

TEST_CASE(jtag_boundary_idcode_bypass_sample_preload_extest_reset) {
  Session s = fresh();
  setModeJtag(s, 0x10);
  FakeJtagOcdTarget target;
  target.setIdcode(kAtmega128Id);
  target.setBoundaryBits(205);
  std::vector<uint8_t> pinInput(205, 0);
  for (uint16_t i = 0; i < 205; i++) {
    pinInput[i] = (uint8_t)(((i * 7u + 3u) >> 1) & 1u);
    target.setBoundaryInputBit(i, pinInput[i] != 0);
  }
  std::vector<uint8_t> pinInputBytes;
  packBits(pinInput, pinInputBytes);
  target.attach();
  uint8_t seq = 0x20;
  // Built-in ATmega128 entry resolves 205 boundary bits from IDCODE.
  std::vector<uint8_t> out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_ENTER));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_ENTER, XPRG_ERR_OK);
  CHECK_EQ((int)s.jtagBsActive, 1);
  CHECK_EQ((int)s.jtagBsBsrBits, 205);
  CHECK_EQ((int)s.jtagBsIrBits, 4);
  CHECK(!target.vccEverOutput());

  // IDCODE via explicit IR load + 32-bit DR scan.
  out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_LOAD_IR,
                                        {(uint8_t)XPRG_JTAG_BS_INSTR_IDCODE}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_LOAD_IR, XPRG_ERR_OK);
  CHECK_EQ((int)target.ir(), 0x1);
  out = testutil::send(s, seq++, scanDrBody(32, {0, 0, 0, 0}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_SCAN_DR, XPRG_ERR_OK,
              {(uint8_t)(kAtmega128Id & 0xFF),
               (uint8_t)((kAtmega128Id >> 8) & 0xFF),
               (uint8_t)((kAtmega128Id >> 16) & 0xFF),
               (uint8_t)((kAtmega128Id >> 24) & 0xFF)});

  // BYPASS: 1-bit register captures 0 and delays TDI by one TCK.
  out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_LOAD_IR,
                                        {(uint8_t)XPRG_JTAG_BS_INSTR_BYPASS}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_LOAD_IR, XPRG_ERR_OK);
  CHECK_EQ((int)target.ir(), 0xF);
  out = testutil::send(s, seq++, scanDrBody(8, {0xA5}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_SCAN_DR, XPRG_ERR_OK,
              {(uint8_t)(((0xA5 & 0x7F) << 1) & 0xFF)});

  // SAMPLE/PRELOAD captures pins into TDO and preloads the latch without
  // driving them.
  out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_LOAD_IR,
                                        {(uint8_t)XPRG_JTAG_BS_INSTR_SAMPLE}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_LOAD_IR, XPRG_ERR_OK);
  CHECK(!target.extestActive());
  std::vector<uint8_t> preload(205, 0);
  for (uint16_t i = 0; i < 205; i++) preload[i] = (uint8_t)((i * 3u) & 1u);
  std::vector<uint8_t> preloadBytes;
  packBits(preload, preloadBytes);
  out = testutil::send(s, seq++, scanDrBody(205, preloadBytes));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_SCAN_DR, XPRG_ERR_OK,
              pinInputBytes);
  for (uint16_t i = 0; i < 205; i++) {
    CHECK_EQ((int)target.boundaryLatchBit(i), (int)preload[i]);
    CHECK(!target.boundaryDriveBit(i));  // SAMPLE/PRELOAD does not drive
  }

  // EXTEST drives the latched pattern as soon as loaded; Capture-DR samples
  // the external pins and Update-DR updates the driven outputs.
  out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_LOAD_IR,
                                        {(uint8_t)XPRG_JTAG_BS_INSTR_EXTEST}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_LOAD_IR, XPRG_ERR_OK);
  CHECK(target.extestActive());
  for (uint16_t i = 0; i < 205; i++) {
    CHECK_EQ((int)target.boundaryDriveBit(i), (int)preload[i]);
  }
  std::vector<uint8_t> drive(205, 0);
  for (uint16_t i = 0; i < 205; i++) drive[i] = (uint8_t)((i * 5u + 1u) & 1u);
  std::vector<uint8_t> driveBytes;
  packBits(drive, driveBytes);
  out = testutil::send(s, seq++, scanDrBody(205, driveBytes));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_SCAN_DR, XPRG_ERR_OK,
              pinInputBytes);
  CHECK_EQ(target.extestUpdateCount(), 1);
  for (uint16_t i = 0; i < 205; i++) {
    CHECK_EQ((int)target.boundaryLatchBit(i), (int)drive[i]);
    CHECK_EQ((int)target.boundaryDriveBit(i), (int)drive[i]);
  }

  // AVR_RESET 1-bit reset register (public AVR instruction 0xC).
  target.setPc(0x0123);
  out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_LOAD_IR,
                                        {(uint8_t)XPRG_JTAG_BS_INSTR_AVR_RESET}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_LOAD_IR, XPRG_ERR_OK);
  out = testutil::send(s, seq++, scanDrBody(1, {0x01}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_SCAN_DR, XPRG_ERR_OK,
              {0x00});
  CHECK(target.resetHeld());
  CHECK_EQ((int)target.pc(), 0);
  out = testutil::send(s, seq++, scanDrBody(1, {0x00}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_SCAN_DR, XPRG_ERR_OK,
              {0x01});
  CHECK(!target.resetHeld());

  // USERCODE is not defined by the ATmega128 datasheet; without host BSDL
  // opcode the class is rejected cleanly.
  out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_LOAD_IR,
                                        {(uint8_t)XPRG_JTAG_BS_INSTR_USERCODE}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_LOAD_IR,
              XPRG_ERR_ILLEGAL_PARAM);

  out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_LEAVE));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_LEAVE, XPRG_ERR_OK);
  CHECK_EQ((int)s.jtagBsActive, 0);
  expectPinsReleased();
  CHECK(!target.vccEverOutput());
  // Idempotent LEAVE is pin-silent.
  hosthal::clearEvents();
  out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_LEAVE));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_LEAVE, XPRG_ERR_OK);
  CHECK(!hasHardwareActivity());
}

TEST_CASE(jtag_boundary_bsdl_host_supplied_ir_bsr_opcodes_and_raw_scans) {
  Session s = fresh();
  setModeJtag(s, 0x10);
  FakeJtagOcdTarget target;
  // Generic Atmel IDCODE with no built-in boundary table entry.
  target.setIdcode((0x9600u << 12) | (0x01Fu << 1) | 1u);
  target.setIrBits(8);
  target.setBoundaryBits(40);
  target.setUserCode(0x81, 0xCAFEBABEu);
  std::vector<uint8_t> pinInput(40, 0);
  for (uint16_t i = 0; i < 40; i++) {
    pinInput[i] = (uint8_t)(i & 1u);
    target.setBoundaryInputBit(i, pinInput[i] != 0);
  }
  std::vector<uint8_t> pinInputBytes;
  packBits(pinInput, pinInputBytes);
  target.attach();
  uint8_t seq = 0x40;
  setBsParams(s, seq, 8, 40, 0);  // IR 8 bits, BSR 40 bits, auto IDCODE
  setBsOpcode(s, seq, XPRG_JTAG_BS_INSTR_USERCODE, 0x81);
  std::vector<uint8_t> out =
      testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_ENTER));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_ENTER, XPRG_ERR_OK);
  CHECK_EQ((int)s.jtagBsIrBits, 8);
  CHECK_EQ((int)s.jtagBsBsrBits, 40);

  // Host-supplied USERCODE opcode/DSR returns the 32-bit code.
  out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_LOAD_IR,
                                        {(uint8_t)XPRG_JTAG_BS_INSTR_USERCODE}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_LOAD_IR, XPRG_ERR_OK);
  CHECK_EQ((int)target.ir(), 0x81);
  out = testutil::send(s, seq++, scanDrBody(32, {0, 0, 0, 0}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_SCAN_DR, XPRG_ERR_OK,
              {0xBE, 0xBA, 0xFE, 0xCA});

  // Raw IR scan command shifts the configured 8-bit IR length.
  out = testutil::send(
      s, seq++, bsBody(XPRG_CMD_JTAG_BS_SCAN_IR, {(uint8_t)0x02}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_SCAN_IR, XPRG_ERR_OK,
              {(uint8_t)0x01});
  CHECK_EQ((int)target.ir(), 0x02);
  // SAMPLE with 40-bit host-supplied BSR.
  std::vector<uint8_t> preload(40, 0);
  for (uint16_t i = 0; i < 40; i++) preload[i] = (uint8_t)((i >> 1) & 1u);
  std::vector<uint8_t> preloadBytes;
  packBits(preload, preloadBytes);
  out = testutil::send(s, seq++, scanDrBody(40, preloadBytes));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_SCAN_DR, XPRG_ERR_OK,
              pinInputBytes);
  for (uint16_t i = 0; i < 40; i++) {
    CHECK_EQ((int)target.boundaryLatchBit(i), (int)preload[i]);
  }
  out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_LEAVE));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_LEAVE, XPRG_ERR_OK);
  expectPinsReleased();
  CHECK(!target.vccEverOutput());
}

TEST_CASE(jtag_boundary_multi_device_chain_positions) {
  for (int n = 2; n <= 3; n++) {
    for (int pos = 0; pos < n; pos++) {
      Session s = fresh();
      std::vector<FakeClassicJtagTarget> filler((size_t)n);
      FakeJtagOcdTarget target;
      target.setIdcode(kAtmega128Id);
      // Host-supplied 64-bit boundary register, 4-bit IR, auto IDCODE.
      target.setBoundaryBits(64);
      std::vector<uint8_t> pinInput(64, 0);
      for (uint16_t i = 0; i < 64; i++) {
        pinInput[i] = (uint8_t)((i * 3u + 1u) & 1u);
        target.setBoundaryInputBit(i, pinInput[i] != 0);
      }
      std::vector<uint8_t> pinInputBytes;
      packBits(pinInput, pinInputBytes);
      std::vector<FakeJtagTap*> devs;
      for (int i = 0; i < n; i++) {
        if (i == pos) {
          devs.push_back(&target);
        } else {
          filler[(size_t)i].setIdcode(nonAtmelId(i));
          devs.push_back(&filler[(size_t)i]);
        }
      }
      FakeJtagChain chain;
      for (int i = 0; i < n; i++) chain.addDevice(devs[(size_t)i]);
      chain.attach();
      setModeJtag(s, 0x50);
      uint8_t seq = 0x60;
      std::vector<uint8_t> out =
          testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_CHAIN_LEN,
                                              (uint8_t)n));
      xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                             XPRG_ERR_OK);
      out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_CHAIN_POS,
                                                (uint8_t)pos));
      xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                             XPRG_ERR_OK);
      setBsParams(s, seq, 4, 64, 0);
      out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_ENTER));
      expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_ENTER, XPRG_ERR_OK);
      CHECK_EQ((int)s.jtagIdcode, (int)kAtmega128Id);
      out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_LOAD_IR,
                                            {(uint8_t)XPRG_JTAG_BS_INSTR_SAMPLE}));
      expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_LOAD_IR,
                  XPRG_ERR_OK);
      CHECK_EQ((int)target.ir(), 0x2);
      for (int i = 0; i < n; i++) {
        if (i != pos) CHECK_EQ((int)filler[(size_t)i].ir(), 0x0F);
      }
      std::vector<uint8_t> preload(64, 0);
      for (uint16_t i = 0; i < 64; i++) preload[i] = (uint8_t)((i * 5u) & 1u);
      std::vector<uint8_t> preloadBytes;
      packBits(preload, preloadBytes);
      out = testutil::send(s, seq++, scanDrBody(64, preloadBytes));
      expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_SCAN_DR,
                  XPRG_ERR_OK, pinInputBytes);
      for (uint16_t i = 0; i < 64; i++) {
        CHECK_EQ((int)target.boundaryLatchBit(i), (int)preload[i]);
      }
      // EXTEST in the chain drives only the target boundary latch.
      out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_LOAD_IR,
                                            {(uint8_t)XPRG_JTAG_BS_INSTR_EXTEST}));
      expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_LOAD_IR,
                  XPRG_ERR_OK);
      CHECK(target.extestActive());
      for (uint16_t i = 0; i < 64; i++) {
        CHECK_EQ((int)target.boundaryDriveBit(i), (int)preload[i]);
      }
      out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_LEAVE));
      expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_LEAVE, XPRG_ERR_OK);
      CHECK_EQ((int)s.jtagBsActive, 0);
      expectPinsReleased();
      CHECK(!chain.vccEverOutput());
    }
  }
}

TEST_CASE(jtag_boundary_validation_errors_and_activity_gating) {
  // SET_PARAM validation.
  Session s = fresh();
  setModeJtag(s, 0x10);
  uint8_t seq = 0x70;
  std::vector<uint8_t> out =
      testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_BSDL_IR_LEN, 0));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_BSDL_IR_LEN, 33));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(s, seq++, param16Body(XPRG_PARAM_JTAG_BSDL_BSR_LEN,
                                             1025));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_BSDL_PART, 3));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_ILLEGAL_PARAM);
  // Opcode class out of range and opcode wider than IR length.
  std::vector<uint8_t> op = {CMD_XPROG, XPRG_CMD_SET_PARAM,
                             XPRG_PARAM_JTAG_BSDL_OPCODE, 6, 0, 0, 0, 1};
  out = testutil::send(s, seq++, op);
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_ILLEGAL_PARAM);
  op = {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_JTAG_BSDL_OPCODE, 4,
        0, 0, 0, 0x10};
  out = testutil::send(s, seq++, op);
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_ILLEGAL_PARAM);
  // 8-bit IR with a 2-device chain is rejected before pin activity.
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_CHAIN_LEN, 2));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_BSDL_IR_LEN, 8));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_ILLEGAL_PARAM);
  // Reset chain to 1 for subsequent checks.
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_CHAIN_LEN, 1));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);

  // Operations before ENTER fail without touching pins.
  hosthal::clearEvents();
  out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_LOAD_IR, {1}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_LOAD_IR,
              XPRG_ERR_FAILED);
  CHECK(!hasHardwareActivity());
  out = testutil::send(s, seq++, scanDrBody(8, {0}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_SCAN_DR,
              XPRG_ERR_FAILED);
  CHECK(!hasHardwareActivity());
  out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_ENTER, {0}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_ENTER,
              XPRG_ERR_FAILED);
  CHECK(!hasHardwareActivity());
  out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_LEAVE));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_LEAVE, XPRG_ERR_OK);
  CHECK(!hasHardwareActivity());

  // Non-Atmel IDCODE: ENTER fails and releases pins without driving VCC.
  FakeJtagOcdTarget bad;
  bad.setIdcode(nonAtmelId(9));
  bad.attach();
  out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_ENTER));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_ENTER,
              XPRG_ERR_FAILED);
  CHECK_EQ((int)s.jtagBsActive, 0);
  expectPinsReleased();
  CHECK(!bad.vccEverOutput());

  // Atmel IDCODE with no built-in table entry and BSR_LEN=0 fails cleanly.
  FakeJtagOcdTarget generic;
  generic.setIdcode((0x9601u << 12) | (0x01Fu << 1) | 1u);
  generic.attach();
  out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_ENTER));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_ENTER,
              XPRG_ERR_ILLEGAL_PARAM);
  CHECK_EQ((int)s.jtagBsActive, 0);
  expectPinsReleased();

  // Explicit part mismatch rejected after IDCODE and pins released.
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_BSDL_PART, 2));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);  // ATmega16 expected
  out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_ENTER));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_ENTER,
              XPRG_ERR_FAILED);  // target is 0x9601
  CHECK_EQ((int)s.jtagBsActive, 0);
  expectPinsReleased();

  // ATmega16 built-in table (141 boundary bits) resolves by IDCODE.
  FakeJtagOcdTarget m16;
  m16.setIdcode(kAtmega16Id);
  m16.setBoundaryBits(141);
  m16.attach();
  std::vector<uint8_t> zeroBits(141, 0), zeroBytes;
  packBits(zeroBits, zeroBytes);
  // Boundary input vector already zero; scan 141 bits under SAMPLE.
  out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_ENTER));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_ENTER, XPRG_ERR_OK);
  CHECK_EQ((int)s.jtagBsBsrBits, 141);
  out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_LOAD_IR,
                                        {(uint8_t)XPRG_JTAG_BS_INSTR_SAMPLE}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_LOAD_IR, XPRG_ERR_OK);
  std::vector<uint8_t> inBytes = frameBytes(141);
  out = testutil::send(s, seq++, scanDrBody(141, inBytes));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_SCAN_DR, XPRG_ERR_OK,
              zeroBytes);
  // Malformed scan lengths and out-of-range bit counts are rejected without
  // pin activity.
  hosthal::clearEvents();
  out = testutil::send(s, seq++, scanDrBody(0, {}));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_SCAN_DR,
              XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(s, seq++, scanDrBody(141, {}));  // missing data bytes
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_SCAN_DR,
              XPRG_ERR_FAILED);
  CHECK(!hasHardwareActivity());
  out = testutil::send(s, seq++, bsBody(XPRG_CMD_JTAG_BS_LEAVE));
  expectFrame(out, (uint8_t)(seq - 1), XPRG_CMD_JTAG_BS_LEAVE, XPRG_ERR_OK);
  expectPinsReleased();
  CHECK(!m16.vccEverOutput());

  // Built-in lookup helper contract.
  uint16_t bits = 0;
  uint8_t ir = 0;
  CHECK(jtagBsdlLookup(0x9702u, bits, ir));
  CHECK_EQ((int)bits, 205);
  CHECK_EQ((int)ir, 4);
  CHECK(jtagBsdlLookup(0x9403u, bits, ir));
  CHECK_EQ((int)bits, 141);
  CHECK(!jtagBsdlLookup(0x1234u, bits, ir));
}
