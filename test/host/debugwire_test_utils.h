/*
  debugwire_test_utils.h
  Shared helpers for the XPROG/debugWIRE host tests: request builders,
  SET_PARAM configuration matching FakeDebugWireTarget defaults, mode/enter
  helpers and pin-safety checks.
*/

#pragma once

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
#include "fake_debugwire_target.h"

namespace dwtest {

inline std::vector<uint8_t> param8Body(uint8_t param, uint8_t value) {
  return {CMD_XPROG, XPRG_CMD_SET_PARAM, param, value};
}

inline std::vector<uint8_t> param16Body(uint8_t param, uint16_t value) {
  return {CMD_XPROG, XPRG_CMD_SET_PARAM, param,
          (uint8_t)(value >> 8), (uint8_t)value};
}

inline std::vector<uint8_t> param4Body(uint8_t param, uint8_t a, uint8_t b,
                                       uint8_t c, uint8_t d) {
  return {CMD_XPROG, XPRG_CMD_SET_PARAM, param, a, b, c, d};
}

inline std::vector<uint8_t> writeBody(uint8_t memType, uint8_t writeMode,
                                      uint32_t addr,
                                      const std::vector<uint8_t>& data) {
  std::vector<uint8_t> b = {
      CMD_XPROG, XPRG_CMD_WRITE_MEM, memType, writeMode,
      (uint8_t)(addr >> 24), (uint8_t)(addr >> 16),
      (uint8_t)(addr >> 8), (uint8_t)addr,
      (uint8_t)(data.size() >> 8), (uint8_t)data.size()};
  b.insert(b.end(), data.begin(), data.end());
  return b;
}

inline std::vector<uint8_t> readBody(uint8_t memType, uint32_t addr,
                                     uint16_t len) {
  return {CMD_XPROG, XPRG_CMD_READ_MEM, memType,
          (uint8_t)(addr >> 24), (uint8_t)(addr >> 16),
          (uint8_t)(addr >> 8), (uint8_t)addr,
          (uint8_t)(len >> 8), (uint8_t)len};
}

inline std::vector<uint8_t> eraseBody(uint8_t type, uint32_t addr) {
  return {CMD_XPROG, XPRG_CMD_ERASE, type,
          (uint8_t)(addr >> 24), (uint8_t)(addr >> 16),
          (uint8_t)(addr >> 8), (uint8_t)addr};
}

inline void setModeDebugWire(Session& s, uint8_t seq = 0x10) {
  std::vector<uint8_t> out =
      testutil::send(s, seq, {CMD_XPROG_SETMODE, XPRG_MODE_DEBUGWIRE});
  cmdtest::expectSimpleResponse(out, seq, CMD_XPROG_SETMODE, STATUS_CMD_OK);
}

inline void configureDw(Session& s, uint8_t& seq, uint16_t flashPage = 128,
                        uint16_t spmPc = 0x3F00, uint8_t rampzAddr = 0) {
  std::vector<uint8_t> out =
      testutil::send(s, seq++, param16Body(XPRG_PARAM_FLPAGESIZE, flashPage));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_DWDR_ADDR, 0x31));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_DW_SPMCSR_ADDR, 0x37));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  out = testutil::send(s, seq++,
                       param4Body(XPRG_PARAM_DW_EEPROM_REGS, 0x22, 0x21,
                                  0x1F, 0x20));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  out = testutil::send(s, seq++, param16Body(XPRG_PARAM_DW_SPM_PC, spmPc));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  if (rampzAddr != 0) {
    out = testutil::send(
        s, seq++, param8Body(XPRG_PARAM_DW_RAMPZ_ADDR, rampzAddr));
    xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                           XPRG_ERR_OK);
  }
}

inline void enterDebugWire(Session& s, FakeDebugWireTarget& target,
                           uint8_t seq = 0x10) {
  setModeDebugWire(s, seq);
  target.attach();
  std::vector<uint8_t> out =
      testutil::send(s, (uint8_t)(seq + 1),
                     {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, (uint8_t)(seq + 1), XPRG_CMD_ENTER_PROGMODE,
                         XPRG_ERR_OK);
}

inline void enterDebugWireStatus(Session& s, FakeDebugWireTarget& target,
                                 uint8_t seq, uint8_t status) {
  setModeDebugWire(s, seq);
  target.attach();
  std::vector<uint8_t> out =
      testutil::send(s, (uint8_t)(seq + 1),
                     {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, (uint8_t)(seq + 1), XPRG_CMD_ENTER_PROGMODE,
                         status);
}

inline bool everPinOutput(uint8_t logicalPin) {
  if (!xprogtest::pinMapped(logicalPin)) return false;
  const uint8_t port = xprogtest::adapterPort(logicalPin);
  const uint8_t mask = xprogtest::adapterMask(logicalPin);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = 0; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DdrWrite && ev[i].a == port &&
        (ev[i].b & mask) != 0) {
      return true;
    }
  }
  return false;
}

inline bool dwPinReleased() { return !xprogtest::pinDdrBit(DEBUGWIRE_PIN_DATA); }

}  // namespace dwtest
