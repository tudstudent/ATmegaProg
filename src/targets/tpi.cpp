/*
  tpi.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  ScratchMonkey-parity TPI bit-bang engine on the shield XPROG adapter
  logical pins (XPROG_PIN_VCC/CLK/DATA/RESET/GND): 12-bit frames (start low,
  8 data bits LSB-first, even parity, 2 stop bits high), half-duplex DATA,
  bounded response start-bit scan and NVM busy/NVMEN polling.
  Compiled for the shield frontend only.
*/

#include "../config.h"

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

#include "../V2commands.h"
#include "../hal/hal.h"
#include "../programmer/session.h"
#include "../frontends/frontend.h"
#include "tpi.h"

namespace {

// Bit-bang phase delay (data setup, clock high, clock low). Three phases per
// bit -> ~333 kbps nominal on 1 us HAL granularity; host tests use virtual
// time. Real targets accept much slower TPI clocks.
const uint8_t kTpiPhaseDelayUs = 1;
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

// Send one bit: set DATA while CLK low, setup delay, CLK high, CLK low.
void tpiSendBit(bool bit) {
  zifWrite(XPROG_PIN_DATA, bit);
  halDelayUs(kTpiPhaseDelayUs);
  zifWrite(XPROG_PIN_CLK, true);
  halDelayUs(kTpiPhaseDelayUs);
  zifWrite(XPROG_PIN_CLK, false);
  halDelayUs(kTpiPhaseDelayUs);
}

// Read one bit: raise CLK, wait, sample DATA, lower CLK.
bool tpiReadBit() {
  zifWrite(XPROG_PIN_CLK, true);
  halDelayUs(kTpiPhaseDelayUs);
  const bool bit = zifRead(XPROG_PIN_DATA);
  zifWrite(XPROG_PIN_CLK, false);
  halDelayUs(kTpiPhaseDelayUs);
  return bit;
}

// Send one 12-bit TPI frame: start(0), 8 data LSB-first, even parity, 2 stop.
// Leaves DATA released to input pull-up after the frame (half-duplex).
void tpiSendByte(uint8_t b) {
  zifMode(XPROG_PIN_DATA, HAL_OUTPUT);
  tpiSendBit(false);  // start bit
  uint8_t parity = 0;
  for (uint8_t i = 0; i < 8; i++) {
    const bool bit = ((b >> i) & 1) != 0;
    tpiSendBit(bit);
    if (bit) parity ^= 1;
  }
  tpiSendBit(parity != 0);
  tpiSendBit(true);  // stop 1
  tpiSendBit(true);  // stop 2
  zifMode(XPROG_PIN_DATA, HAL_INPUT_PULLUP);
}

// Read one 12-bit TPI frame after releasing DATA to input pull-up. Scans up
// to 256 clock slots for the low start bit, validates parity and both stop
// bits. Returns XPRG_ERR_OK / XPRG_ERR_TIMEOUT / XPRG_ERR_FAILED.
uint8_t tpiReadByte(uint8_t& value) {
  zifMode(XPROG_PIN_DATA, HAL_INPUT_PULLUP);
  uint16_t slot = 0;
  for (; slot < kTpiStartScanSlots; slot++) {
    if (!tpiReadBit()) break;  // low start bit
  }
  if (slot >= kTpiStartScanSlots) return XPRG_ERR_TIMEOUT;

  uint8_t data = 0;
  uint8_t parity = 0;
  for (uint8_t i = 0; i < 8; i++) {
    const bool bit = tpiReadBit();
    if (bit) {
      data |= (uint8_t)(1u << i);
      parity ^= 1;
    }
  }
  const bool parityBit = tpiReadBit();
  const bool stop1 = tpiReadBit();
  const bool stop2 = tpiReadBit();
  if (parityBit != (parity != 0) || !stop1 || !stop2) {
    return XPRG_ERR_FAILED;
  }
  value = data;
  return XPRG_ERR_OK;
}

uint8_t tpiReadCs(uint8_t reg, uint8_t& value) {
  tpiSendByte((uint8_t)(kTpiCmdSldcs | reg));
  return tpiReadByte(value);
}

// ScratchMonkey SetPointerRegister(&addr be32): SSTPR+0 <- LSB, SSTPR+1 <- 2nd.
void tpiSetPointer(uint16_t address) {
  tpiSendByte((uint8_t)(kTpiCmdSstpr + 0));
  tpiSendByte((uint8_t)(address & 0xFF));
  tpiSendByte((uint8_t)(kTpiCmdSstpr + 1));
  tpiSendByte((uint8_t)((address >> 8) & 0xFF));
}

void tpiSetNvmCommand(Session& s, uint8_t cmd) {
  tpiSendByte((uint8_t)(kTpiCmdSout | tpiSioAddr(s.xprogNvmCmdReg)));
  tpiSendByte(cmd);
}

// Bounded poll of NVMCSR.NVMBSY (bit7) via SIN NVMCSR.
uint8_t tpiPollNvmReady(Session& s) {
  for (uint16_t i = 0; i < kTpiBusyPollLimit; i++) {
    tpiSendByte((uint8_t)(kTpiCmdSin | tpiSioAddr(s.xprogNvmCsrReg)));
    uint8_t csr = 0;
    const uint8_t err = tpiReadByte(csr);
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

  zifMode(XPROG_PIN_RESET, HAL_OUTPUT);
  zifMode(XPROG_PIN_CLK, HAL_OUTPUT);
  zifMode(XPROG_PIN_DATA, HAL_OUTPUT);
  zifWrite(XPROG_PIN_CLK, false);
  zifWrite(XPROG_PIN_DATA, false);
  zifWrite(XPROG_PIN_RESET, true);
  zifWrite(XPROG_PIN_VCC, true);
  halDelayMs(150);

  zifWrite(XPROG_PIN_RESET, false);
  halDelayMs(10);

  // Keep TPIDATA high for >= 16 clocks (ScratchMonkey sends 32 HIGH clocks).
  for (uint8_t i = 0; i < kTpiEntryHighClocks; i++) tpiSendBit(true);

  // Remove excessive guard bits.
  tpiSendByte((uint8_t)(kTpiCmdSstcs | kTpiRegTpipcr));
  tpiSendByte(kTpiGuardBits);

  // Identity register must read 0x80.
  uint8_t id = 0;
  uint8_t err = tpiReadCs(kTpiRegTpiir, id);
  if (err != XPRG_ERR_OK) {
    tpiLeave(s);
    return err;
  }
  if (id != kTpiTpiirIdentity) {
    tpiLeave(s);
    return XPRG_ERR_FAILED;
  }

  // Send NVM enable key then poll TPISR.NVMEN (bounded 100 tries).
  tpiSendByte(kTpiCmdSkey);
  for (uint8_t i = 0; i < 8; i++) tpiSendByte(kTpiNvmKey[i]);

  bool nvmen = false;
  for (uint8_t i = 0; i < kTpiNvmenPollLimit; i++) {
    uint8_t sr = 0;
    err = tpiReadCs(kTpiRegTpisr, sr);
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
  zifMode(XPROG_PIN_RESET, HAL_OUTPUT);
  zifWrite(XPROG_PIN_RESET, true);
  zifMode(XPROG_PIN_DATA, HAL_INPUT);
  zifMode(XPROG_PIN_CLK, HAL_INPUT);
  s.progMode = STK_PROGMODE_NONE;
}

uint8_t tpiErase(Session& s, uint8_t eraseType, uint32_t address) {
  tpiSetPointer((uint16_t)(address & 0xFFFF));
  tpiSetNvmCommand(s, eraseType == XPRG_ERASE_CONFIG ? kTpiNvmCmdSectionErase
                                                     : kTpiNvmCmdChipErase);
  tpiSendByte(kTpiCmdSst);
  tpiSendByte(0xFF);  // dummy byte triggers erase
  uint8_t err = tpiPollNvmReady(s);
  if (err != XPRG_ERR_OK) return err;
  tpiSetNvmCommand(s, kTpiNvmCmdNoop);
  return tpiPollNvmReady(s);
}

uint8_t tpiWriteMemory(Session& s, uint32_t address, const uint8_t* data,
                       uint16_t len) {
  tpiSetPointer((uint16_t)(address & 0xFFFF));
  tpiSetNvmCommand(s, kTpiNvmCmdWordWrite);
  for (uint16_t i = 0; i < len; i += 2) {
    tpiSendByte(kTpiCmdSstPi);
    tpiSendByte(data[i]);
    tpiSendByte(kTpiCmdSstPi);
    tpiSendByte(data[i + 1]);
    const uint8_t err = tpiPollNvmReady(s);
    if (err != XPRG_ERR_OK) return err;
  }
  tpiSetNvmCommand(s, kTpiNvmCmdNoop);
  return tpiPollNvmReady(s);
}

uint8_t tpiReadMemory(Session& s, uint32_t address, uint8_t* out,
                      uint16_t len) {
  tpiSetPointer((uint16_t)(address & 0xFFFF));
  for (uint16_t i = 0; i < len; i++) {
    tpiSendByte(kTpiCmdSldPi);
    uint8_t v = 0;
    const uint8_t err = tpiReadByte(v);
    if (err != XPRG_ERR_OK) return err;
    out[i] = v;
  }
  return XPRG_ERR_OK;
}

#endif /* ATMEGAPROG_FRONTEND_SHIELD */
