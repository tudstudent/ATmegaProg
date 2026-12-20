/*
  tpi.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Tiny Programming Interface (TPI) engine for reduced-core tinyAVRs on the
  frontend XPROG logical pins (shield ZIF adapter or bare direct D41/D42/D43;
  XPROG_PIN_*). Compiled on both frontends. Functions return XPRG_ERR_* status
  codes from V2commands.h; the XPROG wrapper in protocol/cmd_xprog.cpp
  serializes the responses.
*/

#pragma once

#include <stdint.h>

struct Session;

// Physical entry: VCC/RESET sequencing, 32 high TPIDATA clocks, TPIPCR <- 0x07,
// TPIIR identity == 0x80, SKEY + 8 key bytes, bounded TPISR.NVMEN poll.
// Sets Session::progMode = STK_PROGMODE_TPI on success; on failure restores
// safe pins and returns FAILED/TIMEOUT.
uint8_t tpiEnter(Session& s);

// Stop: RESET high, DATA/CLK inputs, progMode NONE (no protocol frames).
void tpiLeave(Session& s);

// ERASE: pointer + NVMCMD (0x14 for XPRG_ERASE_CONFIG, else 0x10), SST 0xFF,
// poll NVMCSR busy, NVMCMD no-op, poll. Returns OK/FAILED/TIMEOUT.
uint8_t tpiErase(Session& s, uint8_t eraseType, uint32_t address);

// WRITE_MEM: pointer + NVMCMD 0x1D, per 2-byte word SST_PI low, SST_PI high,
// poll NVMCSR; then NVMCMD no-op + poll. len must be even. Returns OK/timeout.
uint8_t tpiWriteMemory(Session& s, uint32_t address, const uint8_t* data,
                       uint16_t len);

// READ_MEM: pointer, then len times SLD_PI + read response byte.
// Returns OK on success, TIMEOUT if a response start bit is not seen within
// 256 clock slots, FAILED on parity/stop-bit framing errors.
uint8_t tpiReadMemory(Session& s, uint32_t address, uint8_t* out, uint16_t len);
