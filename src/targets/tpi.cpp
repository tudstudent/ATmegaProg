/*
  tpi.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  ScratchMonkey-parity TPI engine on the frontend XPROG logical pins
  (XPROG_PIN_VCC/CLK/DATA/RESET/GND) with an optional ATmega2560 USART3
  synchronous fast path (XPRG_PARAM_TPI_USART=1; same 8E2 frame format and
  TXD3/RXD3/XCK3 wiring as the PDI fast path). 12-bit frames (start low, 8
  data bits LSB-first, even parity, 2 stop bits high), half-duplex DATA,
  bounded response start-bit scan and NVM busy/NVMEN polling. Compiled on
  both frontends (shield ZIF adapter pins or bare D41/D42/D43 with external
  VCC; fast path uses D14/D15/XCK3 plus the normal VCC/RESET wiring).
*/

#include "../config.h"


#include "../V2commands.h"
#include "../hal/hal.h"
#include "../programmer/session.h"
#include "../frontends/frontend.h"
#include "tpi.h"

namespace {

// Bit-bang phase delay (data setup, clock high, clock low) comes from
// Session::xprogTpiDelayUs (default 1 -> ~333 kbps nominal on 1 us HAL
// granularity; runtime-selectable via XPRG_PARAM_TPI_DELAY_US). Three phases
// per transmitted bit.
const uint16_t kTpiStartScanSlots = 256;  // response start-bit scan bound
const uint8_t kTpiNvmenPollLimit = 100;   // ScratchMonkey TPISR poll limit
const uint16_t kTpiBusyPollLimit = 200;   // bounded NVMCSR busy poll limit
const uint8_t kTpiEntryHighClocks = 32;   // ScratchMonkey setup clocks

// TPI opcodes (SMoTPI.cpp / AVR TPI instruction set)
const uint8_t kTpiCmdSld = 0x20;
const uint8_t kTpiCmdSldPi = 0x24;
const uint8_t kTpiCmdSin = 0x10;
const uint8_t kTpiCmdSout = 0x90;
const uint8_t kTpiCmdSstcs = 0xC0;
const uint8_t kTpiCmdSst = 0x60;
const uint8_t kTpiCmdSstPi = 0x64;
const uint8_t kTpiCmdSldcs = 0x80;
const uint8_t kTpiCmdSstpr = 0x68;
const uint8_t kTpiCmdSkey = 0xE0;

// TPI control/status registers
const uint8_t kTpiRegTpisr = 0x00;
const uint8_t kTpiRegTpipcr = 0x02;
const uint8_t kTpiRegTpiir = 0x0F;
const uint8_t kTpiTpisrNvmen = (1 << 1);
const uint8_t kTpiTpiirIdentity = 0x80;
const uint8_t kTpiGuardBits = 0x07;  // remove excess direction-change guard bits

// TPI NVM commands / status
const uint8_t kTpiNvmCmdNoop = 0x00;
const uint8_t kTpiNvmCmdChipErase = 0x10;
const uint8_t kTpiNvmCmdSectionErase = 0x14;
const uint8_t kTpiNvmCmdWordWrite = 0x1D;
const uint8_t kTpiNvmCsrBusy = 0x80;

// TPI NVM enable key sequence (ScratchMonkey / AVR datasheet)
const uint8_t kTpiNvmKey[8] = {0xFF, 0x88, 0xD8, 0xCD, 0x45, 0xAB, 0x89, 0x12};

// SIN/SOUT I/O address encoding: upper two bits shifted left by one.
uint8_t tpiSioAddr(uint8_t reg) {
  return (uint8_t)(((reg & 0x30) << 1) | (reg & 0x0F));
}

// Drive TPI RESET and implement AVR079 11.8 PARAM_DISCHARGEDELAY:
//   "This parameter sets a time period for which the reset line has a higher
//    resistance for each time it is toggled. ... When the reset is toggled a
//    resistor of 510ohm will be switched in ... The delay should be set to:
//    t > 510ohm * C."
// On each RESET transition with delay != 0 the firmware releases its RESET
// drive (input high-Z), asserts the external switched 510 ohm discharge sink
// through frontendDischarge(true), waits PARAM_DISCHARGEDELAY ms, releases the
// sink, and only then drives the new RESET level. With delay == 0 the sink is
// not used and no delay is inserted (fallback semantics).
void tpiWriteReset(Session& s, bool level) {
  // TPI always toggles the XPROG logical RESET pin (shield ZIF pin 4 / PF4;
  // bare D43), never the selected package's RESET or the IDC06 ISP reset.
  const uint8_t dischargeMs = s.PARAM_DISCHARGEDELAY_VAL;
  if (dischargeMs) {
    // Release the reset driver first (input/high-Z and latch low) so it
    // cannot fight the 510 ohm discharge sink.
    zifMode(XPROG_PIN_RESET, HAL_INPUT);
    frontendDischarge(true);
    halDelayMs(dischargeMs);
    frontendDischarge(false);
  }
  // Set the PORT output latch to the intended level BEFORE enabling the DDR
  // driver: enabling a DDR whose latch is still low would drive a spurious
  // low glitch on the target reset line (especially after the discharge
  // phase released the line). zifWrite only changes PORT; zifMode(HAL_OUTPUT)
  // then enables the pin without altering the latch.
  zifWrite(XPROG_PIN_RESET, level);
  zifMode(XPROG_PIN_RESET, HAL_OUTPUT);
}

// Send one bit: set DATA while CLK low, setup delay, CLK high, CLK low.
void tpiSendBit(Session& s, bool bit) {
  const uint8_t delay = s.xprogTpiDelayUs;
  zifWrite(XPROG_PIN_DATA, bit);
  halDelayUs(delay);
  zifWrite(XPROG_PIN_CLK, true);
  halDelayUs(delay);
  zifWrite(XPROG_PIN_CLK, false);
  halDelayUs(delay);
}

// Read one bit: raise CLK, wait, sample DATA, lower CLK.
bool tpiReadBit(Session& s) {
  const uint8_t delay = s.xprogTpiDelayUs;
  zifWrite(XPROG_PIN_CLK, true);
  halDelayUs(delay);
  const bool bit = zifRead(XPROG_PIN_DATA);
  zifWrite(XPROG_PIN_CLK, false);
  halDelayUs(delay);
  return bit;
}

// Send one 12-bit TPI frame: start(0), 8 data LSB-first, even parity, 2 stop.
// Leaves DATA released to input pull-up after the frame (half-duplex).
void tpiSendByte(Session& s, uint8_t b) {
  if (s.xprogTpiUsart) {
    // Optional USART3 fast path: identical 8E2 frame format on TXD3/RXD3/XCK3.
    halPdiUsartSendByte(b);
    return;
  }
  zifMode(XPROG_PIN_DATA, HAL_OUTPUT);
  tpiSendBit(s, false);  // start bit
  uint8_t parity = 0;
  for (uint8_t i = 0; i < 8; i++) {
    const bool bit = ((b >> i) & 1) != 0;
    tpiSendBit(s, bit);
    if (bit) parity ^= 1;
  }
  tpiSendBit(s, parity != 0);
  tpiSendBit(s, true);  // stop 1
  tpiSendBit(s, true);  // stop 2
  zifMode(XPROG_PIN_DATA, HAL_INPUT_PULLUP);
}

// Read one 12-bit TPI frame after releasing DATA to input pull-up. Scans up
// to 256 clock slots for the low start bit, validates parity and both stop
// bits. Returns XPRG_ERR_OK / XPRG_ERR_TIMEOUT / XPRG_ERR_FAILED.
uint8_t tpiReadByte(Session& s, uint8_t& value) {
  if (s.xprogTpiUsart) {
    const uint8_t st = halPdiUsartRecvByte(value);
    if (st == 0) return XPRG_ERR_OK;
    return st == 2 ? XPRG_ERR_FAILED : XPRG_ERR_TIMEOUT;
  }
  zifMode(XPROG_PIN_DATA, HAL_INPUT_PULLUP);
  uint16_t slot = 0;
  for (; slot < kTpiStartScanSlots; slot++) {
    if (!tpiReadBit(s)) break;  // low start bit
  }
  if (slot >= kTpiStartScanSlots) return XPRG_ERR_TIMEOUT;

  uint8_t data = 0;
  uint8_t parity = 0;
  for (uint8_t i = 0; i < 8; i++) {
    const bool bit = tpiReadBit(s);
    if (bit) {
      data |= (uint8_t)(1u << i);
      parity ^= 1;
    }
  }
  const bool parityBit = tpiReadBit(s);
  const bool stop1 = tpiReadBit(s);
  const bool stop2 = tpiReadBit(s);
  if (parityBit != (parity != 0) || !stop1 || !stop2) {
    return XPRG_ERR_FAILED;
  }
  value = data;
  return XPRG_ERR_OK;
}

uint8_t tpiReadCs(Session& s, uint8_t reg, uint8_t& value) {
  tpiSendByte(s, (uint8_t)(kTpiCmdSldcs | reg));
  return tpiReadByte(s, value);
}

// ScratchMonkey SetPointerRegister(&addr be32): SSTPR+0 <- LSB, SSTPR+1 <- 2nd.
void tpiSetPointer(Session& s, uint16_t address) {
  tpiSendByte(s, (uint8_t)(kTpiCmdSstpr + 0));
  tpiSendByte(s, (uint8_t)(address & 0xFF));
  tpiSendByte(s, (uint8_t)(kTpiCmdSstpr + 1));
  tpiSendByte(s, (uint8_t)((address >> 8) & 0xFF));
}

void tpiSetNvmCommand(Session& s, uint8_t cmd) {
  tpiSendByte(s, (uint8_t)(kTpiCmdSout | tpiSioAddr(s.xprogNvmCmdReg)));
  tpiSendByte(s, cmd);
}

// Bounded poll of NVMCSR.NVMBSY (bit7) via SIN NVMCSR.
uint8_t tpiPollNvmReady(Session& s) {
  for (uint16_t i = 0; i < kTpiBusyPollLimit; i++) {
    tpiSendByte(s, (uint8_t)(kTpiCmdSin | tpiSioAddr(s.xprogNvmCsrReg)));
    uint8_t csr = 0;
    const uint8_t err = tpiReadByte(s, csr);
    if (err != XPRG_ERR_OK) return err;
    if ((csr & kTpiNvmCsrBusy) == 0) return XPRG_ERR_OK;
  }
  return XPRG_ERR_TIMEOUT;
}

}  // namespace

uint8_t tpiEnter(Session& s) {
  // Adapter pin preparation / power and reset sequencing (SMoHWIF_TPI::Setup).
  zifMode(XPROG_PIN_GND, HAL_OUTPUT);
  zifWrite(XPROG_PIN_GND, false);
  zifMode(XPROG_PIN_VCC, HAL_OUTPUT);
  zifWrite(XPROG_PIN_VCC, false);
  halDelayMs(150);

  if (!s.xprogTpiUsart) {
    zifMode(XPROG_PIN_CLK, HAL_OUTPUT);
    zifMode(XPROG_PIN_DATA, HAL_OUTPUT);
    zifWrite(XPROG_PIN_CLK, false);
    zifWrite(XPROG_PIN_DATA, false);
  } else {
    // Fast path: TPICLK/TPIDATA are carried by USART3 XCK3/TXD3/RXD3, so the
    // bit-bang header DATA/CLK pins stay released inputs.
    zifMode(XPROG_PIN_CLK, HAL_INPUT);
    zifMode(XPROG_PIN_DATA, HAL_INPUT);
  }
  tpiWriteReset(s, true);
  zifWrite(XPROG_PIN_VCC, true);
  halDelayMs(150);

  tpiWriteReset(s, false);
  halDelayMs(10);

  if (s.xprogTpiUsart) {
    // Configures USART3 8E2 sync master and holds TPIDATA high for >= 32
    // TPICLK cycles (>= 16 required by TPI); then frames start with TPIPCR.
    halTpiUsartBegin((uint32_t)s.xprogTpiUsartBaudKhz * 1000UL);
  } else {
    // Keep TPIDATA high for >= 16 clocks (ScratchMonkey sends 32 HIGH clocks).
    for (uint8_t i = 0; i < kTpiEntryHighClocks; i++) tpiSendBit(s, true);
  }

  // Remove excessive guard bits.
  tpiSendByte(s, (uint8_t)(kTpiCmdSstcs | kTpiRegTpipcr));
  tpiSendByte(s, kTpiGuardBits);

  // Identity register must read 0x80.
  uint8_t id = 0;
  uint8_t err = tpiReadCs(s, kTpiRegTpiir, id);
  if (err != XPRG_ERR_OK) {
    tpiLeave(s);
    return err;
  }
  if (id != kTpiTpiirIdentity) {
    tpiLeave(s);
    return XPRG_ERR_FAILED;
  }

  // Send NVM enable key then poll TPISR.NVMEN (bounded 100 tries).
  tpiSendByte(s, kTpiCmdSkey);
  for (uint8_t i = 0; i < 8; i++) tpiSendByte(s, kTpiNvmKey[i]);

  bool nvmen = false;
  for (uint8_t i = 0; i < kTpiNvmenPollLimit; i++) {
    uint8_t sr = 0;
    err = tpiReadCs(s, kTpiRegTpisr, sr);
    if (err != XPRG_ERR_OK) {
      tpiLeave(s);
      return err;
    }
    if (sr & kTpiTpisrNvmen) {
      nvmen = true;
      break;
    }
  }
  if (!nvmen) {
    tpiLeave(s);
    return XPRG_ERR_TIMEOUT;
  }

  s.progMode = STK_PROGMODE_TPI;
  return XPRG_ERR_OK;
}

void tpiLeave(Session& s) {
  // ScratchMonkey Stop: RESET high, DATA/CLK inputs, no protocol frames.
  if (s.xprogTpiUsart) halPdiUsartEnd();
  // PARAM_DISCHARGEDELAY switched 510 ohm discharge is honored on the RESET
  // toggle (see tpiWriteReset); release the sink defensively afterwards.
  tpiWriteReset(s, true);
  frontendDischarge(false);
  zifMode(XPROG_PIN_DATA, HAL_INPUT);
  zifMode(XPROG_PIN_CLK, HAL_INPUT);
  s.progMode = STK_PROGMODE_NONE;
}

uint8_t tpiErase(Session& s, uint8_t eraseType, uint32_t address) {
  tpiSetPointer(s, (uint16_t)(address & 0xFFFF));
  tpiSetNvmCommand(s, eraseType == XPRG_ERASE_CONFIG ? kTpiNvmCmdSectionErase
                                                     : kTpiNvmCmdChipErase);
  tpiSendByte(s, kTpiCmdSst);
  tpiSendByte(s, 0xFF);  // dummy byte triggers erase
  uint8_t err = tpiPollNvmReady(s);
  if (err != XPRG_ERR_OK) return err;
  tpiSetNvmCommand(s, kTpiNvmCmdNoop);
  return tpiPollNvmReady(s);
}

uint8_t tpiWriteMemory(Session& s, uint32_t address, const uint8_t* data,
                       uint16_t len) {
  tpiSetPointer(s, (uint16_t)(address & 0xFFFF));
  tpiSetNvmCommand(s, kTpiNvmCmdWordWrite);
  for (uint16_t i = 0; i < len; i += 2) {
    tpiSendByte(s, kTpiCmdSstPi);
    tpiSendByte(s, data[i]);
    tpiSendByte(s, kTpiCmdSstPi);
    tpiSendByte(s, data[i + 1]);
    const uint8_t err = tpiPollNvmReady(s);
    if (err != XPRG_ERR_OK) return err;
  }
  tpiSetNvmCommand(s, kTpiNvmCmdNoop);
  return tpiPollNvmReady(s);
}

uint8_t tpiReadMemory(Session& s, uint32_t address, uint8_t* out,
                      uint16_t len) {
  tpiSetPointer(s, (uint16_t)(address & 0xFFFF));
  for (uint16_t i = 0; i < len; i++) {
    tpiSendByte(s, kTpiCmdSldPi);
    uint8_t v = 0;
    const uint8_t err = tpiReadByte(s, v);
    if (err != XPRG_ERR_OK) return err;
    out[i] = v;
  }
  return XPRG_ERR_OK;
}
