/*
  xmega_nvm.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  XMEGA PDI instructions + NVM controller engine (LUFA XMEGANVM.c,
  XPROGProtocol.c protocol sequence facts; independent HAL implementation).
  All polling is bounded by a halMillis() deadline plus a hard attempt cap.
  Compiled on both frontends (shield XPROG adapter or bare D41/D42 PDI
  header with external 3.3 V XMEGA supply and level-safe adapter).
*/

#include "../config.h"


#include "../V2commands.h"
#include "../hal/hal.h"
#include "../programmer/session.h"
#include "pdi.h"
#include "jtag.h"
#include "jtag_tap.h"
#include "xmega_nvm.h"
#include "prog_device_apply.h"
#include "prog_device_db.h"

namespace {

// Byte transport: PDI physical bit-bang by default, or 9-bit PDICOM frames
// when XPRG_MODE_JTAG is selected. Protocol bytes/sequences are identical.
void xmegaTx(Session& s, uint8_t b) {
  if (s.xprogMode == XPRG_MODE_JTAG) jtagXmegaSendByte(s, b);
  else pdiSendByte(s, b);
}

uint8_t xmegaRx(Session& s, uint8_t& out) {
  if (s.xprogMode == XPRG_MODE_JTAG) return jtagXmegaRecvByte(s, out);
  return pdiReceiveByte(s, out);
}

// ---- PDI instruction opcodes (XPROGTarget.h) ----
const uint8_t kPdiLds41 = 0x0C;         // LDS(4-byte addr, 1-byte data)
const uint8_t kPdiSts41 = 0x4C;         // STS(4-byte addr, 1-byte data)
const uint8_t kPdiStPtrDirect4 = 0x6B;  // ST pointer direct, 4-byte address
const uint8_t kPdiLdIndirect1 = 0x20;   // LD indirect, 1 byte, no increment
const uint8_t kPdiLdIndirectPi1 = 0x24; // LD indirect post-increment, 1 byte
const uint8_t kPdiRepeat1 = 0xA0;       // REPEAT(1 byte)
const uint8_t kPdiStIndirectPi1 = 0x64; // ST indirect post-increment, 1 byte
const uint8_t kPdiLdcs = 0x80;          // LDCS(reg)
const uint8_t kPdiStcs = 0xC0;          // STCS(reg)
const uint8_t kPdiKey = 0xE0;           // KEY

// ---- PDI registers ----
const uint8_t kPdiRegStatus = 0x00;
const uint8_t kPdiRegReset = 0x01;
const uint8_t kPdiRegCtrl = 0x02;
const uint8_t kPdiStatusNvm = (1 << 1);
const uint8_t kPdiResetKey = 0x59;
const uint8_t kPdiCtrlGuard32 = 0x02;  // guard time 32 bits

// ---- XMEGA NVM register offsets ----
const uint8_t kNvmDat0 = 0x04;
const uint8_t kNvmCmd = 0x0A;
const uint8_t kNvmCtrla = 0x0B;
const uint8_t kNvmStatus = 0x0F;
const uint8_t kNvmCtrlaCmdex = (1 << 0);
const uint8_t kNvmStatusBusy = (1 << 7);

// ---- XMEGA NVM commands (XMEGANVM.h) ----
const uint8_t kNvmCmdChipErase = 0x40;
const uint8_t kNvmCmdReadNvm = 0x43;
const uint8_t kNvmCmdLoadFlashPageBuff = 0x23;
const uint8_t kNvmCmdEraseFlashPageBuff = 0x26;
const uint8_t kNvmCmdFlashCrc = 0x78;
const uint8_t kNvmCmdEraseAppSec = 0x20;
const uint8_t kNvmCmdEraseAppSecPage = 0x22;
const uint8_t kNvmCmdWriteAppSecPage = 0x24;
const uint8_t kNvmCmdAppCrc = 0x38;
const uint8_t kNvmCmdEraseBootSec = 0x68;
const uint8_t kNvmCmdEraseBootSecPage = 0x2A;
const uint8_t kNvmCmdWriteBootSecPage = 0x2C;
const uint8_t kNvmCmdBootCrc = 0x39;
const uint8_t kNvmCmdEraseUserSig = 0x18;
const uint8_t kNvmCmdWriteUserSig = 0x1A;
const uint8_t kNvmCmdWriteFuse = 0x4C;
const uint8_t kNvmCmdWriteLock = 0x08;
const uint8_t kNvmCmdLoadEepromPageBuff = 0x33;
const uint8_t kNvmCmdEraseEepromPageBuff = 0x36;
const uint8_t kNvmCmdEraseEeprom = 0x30;
const uint8_t kNvmCmdEraseEepromPage = 0x32;
const uint8_t kNvmCmdEraseWriteEepromPage = 0x35;

// NVM access key: same 8 bytes as TPI SKEY (sent in this order).
const uint8_t kNvmKey[8] = {0xFF, 0x88, 0xD8, 0xCD, 0x45, 0xAB, 0x89, 0x12};

// Bounded polling: 50 ms deadline plus generous attempt caps (each PDI
// transaction at 1 us half-bit timing is ~0.1 ms, so the deadline normally
// fires first on a stuck target).
const uint32_t kPdiPollTimeoutMs = 50;
const uint16_t kPdiPollAttemptLimit = 2000;
const uint8_t kPdiResetClearLimit = 10;

bool timeoutElapsed(uint32_t startMs) {
  return (uint32_t)(halMillis() - startMs) >= kPdiPollTimeoutMs;
}

void sendAddress(Session& s, uint32_t address) {
  xmegaTx(s, (uint8_t)(address & 0xFF));
  xmegaTx(s, (uint8_t)((address >> 8) & 0xFF));
  xmegaTx(s, (uint8_t)((address >> 16) & 0xFF));
  xmegaTx(s, (uint8_t)((address >> 24) & 0xFF));
}

void sendNvmRegAddress(Session& s, uint8_t reg) {
  sendAddress(s, s.xprogNvmBase | reg);
}

void stsNvmReg(Session& s, uint8_t reg, uint8_t value) {
  xmegaTx(s, kPdiSts41);
  sendNvmRegAddress(s, reg);
  xmegaTx(s, value);
}

void stPointerDirect(Session& s, uint32_t address) {
  xmegaTx(s, kPdiStPtrDirect4);
  sendAddress(s, address);
}

void sendRepeat(Session& s, uint8_t countMinusOne) {
  xmegaTx(s, kPdiRepeat1);
  xmegaTx(s, countMinusOne);
}

// Poll LDCS STATUS.NVMEN. Used by ENTER and as XMEGANVM_WaitWhileNVMBusBusy
// after NVM operations (NVM bus enabled).
uint8_t waitPdiNvmBusReady(Session& s) {
  const uint32_t start = halMillis();
  for (uint16_t i = 0; i < kPdiPollAttemptLimit; i++) {
    if (timeoutElapsed(start)) return XPRG_ERR_TIMEOUT;
    xmegaTx(s, (uint8_t)(kPdiLdcs | kPdiRegStatus));
    uint8_t status = 0;
    const uint8_t err = xmegaRx(s, status);
    if (err != XPRG_ERR_OK) return err;
    if (status & kPdiStatusNvm) return XPRG_ERR_OK;
  }
  return XPRG_ERR_TIMEOUT;
}

// Poll NVM STATUS.BUSY (bit 7): ST pointer direct -> nvmBase|STATUS, then
// LD indirect 1 until ready. Bounded (timeout + attempts).
uint8_t waitNvmControllerBusy(Session& s) {
  stPointerDirect(s, s.xprogNvmBase | kNvmStatus);
  const uint32_t start = halMillis();
  for (uint16_t i = 0; i < kPdiPollAttemptLimit; i++) {
    if (timeoutElapsed(start)) return XPRG_ERR_TIMEOUT;
    xmegaTx(s, kPdiLdIndirect1);
    uint8_t status = 0;
    const uint8_t err = xmegaRx(s, status);
    if (err != XPRG_ERR_OK) return err;
    if ((status & kNvmStatusBusy) == 0) return XPRG_ERR_OK;
  }
  return XPRG_ERR_TIMEOUT;
}

uint8_t readMemory(Session& s, uint32_t address, uint8_t* out,
                   uint16_t len) {
  uint8_t err = waitNvmControllerBusy(s);
  if (err != XPRG_ERR_OK) return err;
  stsNvmReg(s, kNvmCmd, kNvmCmdReadNvm);

  if (len == 1) {
    xmegaTx(s, kPdiLds41);
    sendAddress(s, address);
    return xmegaRx(s, out[0]);
  }

  stPointerDirect(s, address);
  sendRepeat(s, (uint8_t)(len - 1));
  xmegaTx(s, kPdiLdIndirectPi1);
  for (uint16_t i = 0; i < len; i++) {
    err = xmegaRx(s, out[i]);
    if (err != XPRG_ERR_OK) return err;
  }
  return XPRG_ERR_OK;
}

uint8_t writeByteMemory(Session& s, uint8_t cmd, uint32_t address,
                        uint8_t value) {
  uint8_t err = waitNvmControllerBusy(s);
  if (err != XPRG_ERR_OK) return err;
  stsNvmReg(s, kNvmCmd, cmd);
  xmegaTx(s, kPdiSts41);
  sendAddress(s, address);
  xmegaTx(s, value);
  return XPRG_ERR_OK;
}

uint8_t writePageMemory(Session& s, uint8_t writeBuffCmd,
                        uint8_t eraseBuffCmd, uint8_t writePageCmd,
                        uint8_t pageMode, uint32_t address,
                        const uint8_t* data, uint16_t len) {
  uint8_t err;
  if (pageMode & XPRG_WRITE_MODE_ERASE) {
    err = waitNvmControllerBusy(s);
    if (err != XPRG_ERR_OK) return err;
    stsNvmReg(s, kNvmCmd, eraseBuffCmd);
    stsNvmReg(s, kNvmCtrla, kNvmCtrlaCmdex);
  }
  if (len > 0) {
    err = waitNvmControllerBusy(s);
    if (err != XPRG_ERR_OK) return err;
    stsNvmReg(s, kNvmCmd, writeBuffCmd);
    stPointerDirect(s, address);
    sendRepeat(s, (uint8_t)(len - 1));
    xmegaTx(s, kPdiStIndirectPi1);
    for (uint16_t i = 0; i < len; i++) xmegaTx(s, data[i]);
  }
  if (pageMode & XPRG_WRITE_MODE_WRITE) {
    err = waitNvmControllerBusy(s);
    if (err != XPRG_ERR_OK) return err;
    stsNvmReg(s, kNvmCmd, writePageCmd);
    xmegaTx(s, kPdiSts41);
    sendAddress(s, address);
    xmegaTx(s, 0x00);
  }
  return XPRG_ERR_OK;
}

uint8_t eraseMemory(Session& s, uint8_t cmd, uint32_t address) {
  uint8_t err = waitNvmControllerBusy(s);
  if (err != XPRG_ERR_OK) return err;

  if (cmd == kNvmCmdChipErase) {
    stsNvmReg(s, kNvmCmd, cmd);
    stsNvmReg(s, kNvmCtrla, kNvmCtrlaCmdex);
  } else if (cmd == kNvmCmdEraseEeprom) {
    const uint16_t pageSize = s.xprogEepPageSize;
    if (pageSize == 0 || pageSize > 256) return XPRG_ERR_FAILED;
    stsNvmReg(s, kNvmCmd, kNvmCmdEraseEepromPageBuff);
    stsNvmReg(s, kNvmCtrla, kNvmCtrlaCmdex);
    err = waitNvmControllerBusy(s);
    if (err != XPRG_ERR_OK) return err;
    stsNvmReg(s, kNvmCmd, kNvmCmdLoadEepromPageBuff);
    stPointerDirect(s, address);
    sendRepeat(s, (uint8_t)(pageSize - 1));
    xmegaTx(s, kPdiStIndirectPi1);
    for (uint16_t i = 0; i < pageSize; i++) xmegaTx(s, 0x00);
    stsNvmReg(s, kNvmCmd, cmd);
    stsNvmReg(s, kNvmCtrla, kNvmCtrlaCmdex);
  } else {
    stsNvmReg(s, kNvmCmd, cmd);
    xmegaTx(s, kPdiSts41);
    sendAddress(s, address);
    xmegaTx(s, 0x00);
  }

  err = waitPdiNvmBusReady(s);
  if (err != XPRG_ERR_OK) return err;
  return waitNvmControllerBusy(s);
}

uint8_t getCrc(Session& s, uint8_t cmd, uint8_t out[3]) {
  uint8_t err = waitNvmControllerBusy(s);
  if (err != XPRG_ERR_OK) return err;
  stsNvmReg(s, kNvmCmd, cmd);
  stsNvmReg(s, kNvmCtrla, kNvmCtrlaCmdex);
  err = waitPdiNvmBusReady(s);
  if (err != XPRG_ERR_OK) return err;
  err = waitNvmControllerBusy(s);
  if (err != XPRG_ERR_OK) return err;

  stPointerDirect(s, s.xprogNvmBase | kNvmDat0);
  sendRepeat(s, 2);  // 3 CRC bytes
  xmegaTx(s, kPdiLdIndirectPi1);
  uint8_t raw[3] = {0, 0, 0};
  for (uint8_t i = 0; i < 3; i++) {
    err = xmegaRx(s, raw[i]);
    if (err != XPRG_ERR_OK) return err;
  }
  // LUFA XPROGProtocol CRC response: crc>>16 (DAT2), then low16 LE (DAT0, DAT1).
  out[0] = raw[2];
  out[1] = raw[0];
  out[2] = raw[1];
  return XPRG_ERR_OK;
}

}  // namespace

namespace {
// PDI identity read: load NVM CMD = READNVM (0x43) at the current NVMBASE
// and LDS the 3 signature bytes at the fixed XMEGA signature memory address
// 0x01000090 (avrdude.conf memory "signature", offset 0x1000090; XMEGA
// manual 33.12.2/33.12.3.2: read NVM command required for NVM reads).
// No status polling is needed; if the host overrode NVMBASE for a custom
// target this read simply yields an unknown signature and host parameters
// remain in effect.
bool readPdiSignature(Session& s, uint8_t sig[3]) {
  stsNvmReg(s, kNvmCmd, kNvmCmdReadNvm);
  const uint32_t sigBase = 0x01000090UL;
  for (uint8_t i = 0; i < 3; i++) {
    xmegaTx(s, kPdiLds41);
    sendAddress(s, sigBase + i);
    uint8_t v = 0;
    const uint8_t err = xmegaRx(s, v);
    if (err != XPRG_ERR_OK) return false;
    sig[i] = v;
  }
  return true;
}
}  // namespace

uint8_t xmegaEnter(Session& s) {
  const bool jtag = (s.xprogMode == XPRG_MODE_JTAG);
  progDbClearSelection(s);
  if (!jtag) pdiEnablePhysical(s);
  xmegaTx(s, (uint8_t)(kPdiStcs | kPdiRegReset));
  xmegaTx(s, kPdiResetKey);
  xmegaTx(s, (uint8_t)(kPdiStcs | kPdiRegCtrl));
  xmegaTx(s, kPdiCtrlGuard32);
  xmegaTx(s, kPdiKey);
  for (uint8_t i = 0; i < 8; i++) xmegaTx(s, kNvmKey[i]);

  const uint8_t err = waitPdiNvmBusReady(s);
  if (err != XPRG_ERR_OK) {
    // Release the target reset key (best effort) and tristate the adapter.
    xmegaTx(s, (uint8_t)(kPdiStcs | kPdiRegReset));
    xmegaTx(s, 0x00);
    if (jtag) {
      jtagTapReset(s);
      jtagPinsLeave();
    } else {
      pdiDisablePins(s);
    }
    s.progMode = STK_PROGMODE_NONE;
    return err;
  }
  s.progMode = jtag ? STK_PROGMODE_JTAG : STK_PROGMODE_PDI;
  if (!jtag) {
    uint8_t sig[3];
    if (readPdiSignature(s, sig)) {
      uint16_t idx = 0;
      if (progDbFindXmegaBySignature(sig[0], sig[1], sig[2], &idx)) {
        ProgXmegaDevice dev;
        if (progDbGetXmega(idx, &dev) &&
            (dev.flags & PROG_XMEGA_FLAG_PDI) != 0) {
          progDbApplyXmega(s, idx);
        }
      }
    }
  }
  return XPRG_ERR_OK;
}

uint8_t xmegaLeave(Session& s) {
  // Best-effort NVM-bus-ready poll (bounded); leave must still clean up if
  // the target is not responding.
  (void)waitPdiNvmBusReady(s);

  // Clear RESET key; some silicon needs multiple writes before LDCS RESET
  // reads 0x00 (LUFA XMEGANVM_DisablePDI). Bounded loop.
  for (uint8_t i = 0; i < kPdiResetClearLimit; i++) {
    xmegaTx(s, (uint8_t)(kPdiStcs | kPdiRegReset));
    xmegaTx(s, 0x00);
    xmegaTx(s, (uint8_t)(kPdiLdcs | kPdiRegReset));
    uint8_t value = 0;
    const uint8_t err = xmegaRx(s, value);
    if (err != XPRG_ERR_OK) break;
    if (value == 0x00) break;
  }

  if (s.xprogMode == XPRG_MODE_JTAG) {
    jtagTapReset(s);
    jtagPinsLeave();
  } else {
    pdiDisablePins(s);
  }
  s.progMode = STK_PROGMODE_NONE;
  progDbClearSelection(s);
  return XPRG_ERR_OK;
}

uint8_t xmegaErase(Session& s, uint8_t eraseType, uint32_t address) {
  if (eraseType == XPRG_ERASE_EEPROM &&
      (s.xprogEepPageSize == 0 || s.xprogEepPageSize > 256)) {
    return XPRG_ERR_FAILED;  // invalid page size: reject before pin activity
  }
  uint8_t cmd;
  switch (eraseType) {
    case XPRG_ERASE_CHIP:      cmd = kNvmCmdChipErase; break;
    case XPRG_ERASE_APP:       cmd = kNvmCmdEraseAppSec; break;
    case XPRG_ERASE_BOOT:      cmd = kNvmCmdEraseBootSec; break;
    case XPRG_ERASE_EEPROM:    cmd = kNvmCmdEraseEeprom; break;
    case XPRG_ERASE_APP_PAGE:  cmd = kNvmCmdEraseAppSecPage; break;
    case XPRG_ERASE_BOOT_PAGE: cmd = kNvmCmdEraseBootSecPage; break;
    case XPRG_ERASE_EEPROM_PAGE: cmd = kNvmCmdEraseEepromPage; break;
    case XPRG_ERASE_USERSIG:   cmd = kNvmCmdEraseUserSig; break;
    default: return XPRG_ERR_FAILED;  // CONFIG is TPI only; unknown
  }
  return eraseMemory(s, cmd, address);
}

uint8_t xmegaWriteMemory(Session& s, uint8_t memType, uint8_t writeMode,
                         uint32_t address, const uint8_t* data,
                         uint16_t len) {
  uint8_t writeCmd = kNvmCmdWriteAppSecPage;
  uint8_t writeBuffCmd = kNvmCmdLoadFlashPageBuff;
  uint8_t eraseBuffCmd = kNvmCmdEraseFlashPageBuff;
  bool paged = true;
  switch (memType) {
    case XPRG_MEM_TYPE_APPL:
      writeCmd = kNvmCmdWriteAppSecPage;
      break;
    case XPRG_MEM_TYPE_BOOT:
      writeCmd = kNvmCmdWriteBootSecPage;
      break;
    case XPRG_MEM_TYPE_EEPROM:
      writeCmd = kNvmCmdEraseWriteEepromPage;
      writeBuffCmd = kNvmCmdLoadEepromPageBuff;
      eraseBuffCmd = kNvmCmdEraseEepromPageBuff;
      break;
    case XPRG_MEM_TYPE_USERSIG:
      writeCmd = kNvmCmdWriteUserSig;
      break;
    case XPRG_MEM_TYPE_FUSE:
      writeCmd = kNvmCmdWriteFuse;
      paged = false;
      break;
    case XPRG_MEM_TYPE_LOCKBITS:
      writeCmd = kNvmCmdWriteLock;
      paged = false;
      break;
    default:
      return XPRG_ERR_FAILED;  // FACTORY_CALIBRATION is read-only / unknown
  }
  if (!paged) {
    if (len == 0) return XPRG_ERR_FAILED;  // nonpaged byte write needs data
    return writeByteMemory(s, writeCmd, address, data[0]);
  }
  return writePageMemory(s, writeBuffCmd, eraseBuffCmd, writeCmd, writeMode,
                         address, data, len);
}

uint8_t xmegaReadMemory(Session& s, uint32_t address, uint8_t* out,
                        uint16_t len) {
  if (len == 0) return XPRG_ERR_OK;
  return readMemory(s, address, out, len);
}

uint8_t xmegaCrc(Session& s, uint8_t crcType, uint8_t out[3]) {
  uint8_t cmd;
  switch (crcType) {
    case XPRG_CRC_APP:  cmd = kNvmCmdAppCrc; break;
    case XPRG_CRC_BOOT: cmd = kNvmCmdBootCrc; break;
    default:            cmd = kNvmCmdFlashCrc; break;
  }
  return getCrc(s, cmd, out);
}
