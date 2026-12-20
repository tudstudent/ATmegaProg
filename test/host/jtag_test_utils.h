/*
  jtag_test_utils.h
  Shared helpers for XPROG JTAG host tests: SETMODE/SET_PARAM builders and
  classic/XMEGA session setup on top of the bit-level fake JTAG targets.
*/

#pragma once

#include <vector>

#include "V2commands.h"
#include "commands_test_utils.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "test_runner.h"
#include "xprog_test_utils.h"

namespace jtagtest {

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

inline std::vector<uint8_t> param8Body(uint8_t param, uint8_t value) {
  return {CMD_XPROG, XPRG_CMD_SET_PARAM, param, value};
}

inline std::vector<uint8_t> param16Body(uint8_t param, uint16_t value) {
  return {CMD_XPROG, XPRG_CMD_SET_PARAM, param,
          (uint8_t)(value >> 8), (uint8_t)value};
}

inline void setModeJtag(Session& s, uint8_t seq = 0x10) {
  std::vector<uint8_t> out =
      testutil::send(s, seq, {CMD_XPROG_SETMODE, XPRG_MODE_JTAG});
  cmdtest::expectSimpleResponse(out, seq, CMD_XPROG_SETMODE, STATUS_CMD_OK);
}

inline void setVariant(Session& s, uint8_t seq, uint8_t variant) {
  std::vector<uint8_t> out =
      testutil::send(s, seq, param8Body(XPRG_PARAM_JTAG_VARIANT, variant));
  xprogtest::expectXprog(out, seq, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
}

inline void setPageSizeParam(Session& s, uint8_t seq, uint16_t pageSize) {
  std::vector<uint8_t> out =
      testutil::send(s, seq, param16Body(XPRG_PARAM_JTAG_PAGESIZE, pageSize));
  xprogtest::expectXprog(out, seq, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
}

inline void enterJtag(Session& s, uint8_t seq, uint8_t variant) {
  setVariant(s, (uint8_t)(seq - 1), variant);
  std::vector<uint8_t> out =
      testutil::send(s, seq, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, seq, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
}

// Send READ_MEM and return the data payload (starting at body[3]).
inline std::vector<uint8_t> readMem(Session& s, uint8_t seq, uint8_t memType,
                                    uint32_t addr, uint16_t len) {
  std::vector<uint8_t> out =
      testutil::send(s, seq, readBody(memType, addr, len));
  CHECK(testutil::frameIsValid(out));
  std::vector<uint8_t> body = testutil::frameBody(out);
  CHECK_EQ((int)testutil::frameSeq(out), (int)seq);
  CHECK(body.size() >= (size_t)(3 + len));
  CHECK_EQ((int)body[0], CMD_XPROG);
  CHECK_EQ((int)body[1], XPRG_CMD_READ_MEM);
  CHECK_EQ((int)body[2], (int)XPRG_ERR_OK);
  CHECK_EQ(body.size(), (size_t)(3 + len));
  return std::vector<uint8_t>(body.begin() + 3, body.end());
}

}  // namespace jtagtest
