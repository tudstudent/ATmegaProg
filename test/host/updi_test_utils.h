/*
  updi_test_utils.h
  Shared helpers for the XPROG/UPDI host tests: XPROG request builders,
  SETMODE/SET_PARAM/ENTER helpers with the bit-level FakeUpdiTarget.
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
#include "fake_updi_target.h"

namespace upditest {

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

inline std::vector<uint8_t> param16Body(uint8_t param, uint16_t value) {
  return {CMD_XPROG, XPRG_CMD_SET_PARAM, param,
          (uint8_t)(value >> 8), (uint8_t)value};
}

inline std::vector<uint8_t> param8Body(uint8_t param, uint8_t value) {
  return {CMD_XPROG, XPRG_CMD_SET_PARAM, param, value};
}

inline std::vector<uint8_t> param32Body(uint8_t param, uint32_t value) {
  return {CMD_XPROG, XPRG_CMD_SET_PARAM, param,
          (uint8_t)(value >> 24), (uint8_t)(value >> 16),
          (uint8_t)(value >> 8), (uint8_t)value};
}

inline std::vector<uint8_t> crcBody(uint8_t type) {
  return {CMD_XPROG, XPRG_CMD_CRC, type};
}

inline void setParam32Ok(Session& s, uint8_t& seq, uint8_t param,
                         uint32_t value) {
  std::vector<uint8_t> out =
      testutil::send(s, seq++, param32Body(param, value));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
}

inline void setModeUpdi(Session& s, uint8_t seq = 0x10) {
  std::vector<uint8_t> out =
      testutil::send(s, seq, {CMD_XPROG_SETMODE, XPRG_MODE_UPDI});
  cmdtest::expectSimpleResponse(out, seq, CMD_XPROG_SETMODE, STATUS_CMD_OK);
}

inline void enterUpdiExpectStatus(Session& s, FakeUpdiTarget& target,
                                  uint8_t seq, uint8_t status) {
  setModeUpdi(s, seq);
  target.attach();
  std::vector<uint8_t> out =
      testutil::send(s, (uint8_t)(seq + 1),
                     {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, (uint8_t)(seq + 1), XPRG_CMD_ENTER_PROGMODE,
                         status);
}

inline void enterUpdi(Session& s, FakeUpdiTarget& target, char ver,
                      uint8_t seq = 0x10) {
  target.setSibVersion(ver);
  enterUpdiExpectStatus(s, target, seq, XPRG_ERR_OK);
}

inline void setUpdiParams(Session& s, uint8_t& seq, uint16_t nvmBase = 0x1000,
                          uint16_t flashPage = 64, uint16_t eepPage = 32) {
  std::vector<uint8_t> out =
      testutil::send(s, seq++, param16Body(XPRG_PARAM_NVMCMD_ADDRX, nvmBase));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  out = testutil::send(s, seq++, param16Body(XPRG_PARAM_FLPAGESIZE, flashPage));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  out = testutil::send(s, seq++, param16Body(XPRG_PARAM_EEPPAGESIZE, eepPage));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
}

inline void expectRead(Session& s, uint8_t seq, uint8_t memType,
                       uint32_t addr, uint16_t len,
                       const std::vector<uint8_t>& data) {
  std::vector<uint8_t> out =
      testutil::send(s, seq, readBody(memType, addr, len));
  xprogtest::expectXprog(out, seq, XPRG_CMD_READ_MEM, XPRG_ERR_OK, data);
}

inline std::vector<uint8_t> flashBaseBytes(uint32_t base, uint32_t n) {
  std::vector<uint8_t> v(n);
  for (uint32_t i = 0; i < n; i++) v[i] = (uint8_t)(base + i);
  return v;
}

}  // namespace upditest
