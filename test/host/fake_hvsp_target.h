/*
  fake_hvsp_target.h
  Host-side bit-level fake HVSP target on the selected frontend HVSP pins.
  Shield package 4 (ATtiny84): SCI=2, SDI=7, SII=34, SDO=35.
  Bare profiles 12/13: SCI=31 (D44/PL5), SDI=32 (D45/PL4), SII=33 (D46/PL3),
  SDO=34 (D47/PL2).

  Watches port writes via hosthal::setPinObserver and decodes the 11-clock
  HVSP transfers used by doubleTransfer(): leading 0, 8 instruction bits on
  SII + 8 data bits on SDI MSB-first, 2 stop zero bits. SDO response bits are
  driven during clock pulses P0..P7 (MSB-first) from the preloaded response
  byte; read instructions (0x68/0x78/0x7A/0x6A preload) arm the byte returned
  by the following transfer, matching the host/ScratchMonkey sequence.
  A read observer (halPinGet) models busy polling: SDO goes low for
  busyPolls reads (or forever) after an erase/program trigger and then high.
*/

#pragma once

#include <cstdint>
#include <map>
#include <utility>
#include <vector>

#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"

class FakeHvspTarget {
 public:
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  static const uint8_t kSciPin = 2;
  static const uint8_t kSdiPin = 7;
  static const uint8_t kSiiPin = 34;
  static const uint8_t kSdoPin = 35;
#else
  static const uint8_t kSciPin = 31;
  static const uint8_t kSdiPin = 32;
  static const uint8_t kSiiPin = 33;
  static const uint8_t kSdoPin = 34;
#endif

  typedef std::pair<uint8_t, uint8_t> Xfer;  // {data (SDI), instr (SII)}

  FakeHvspTarget() {
    sci_ = pinOf(kSciPin);
    sdi_ = pinOf(kSdiPin);
    sii_ = pinOf(kSiiPin);
    sdo_ = pinOf(kSdoPin);
    for (int i = 0; i < 256; i++) {
      bufLo_[i] = 0xFF;
      bufHi_[i] = 0xFF;
      bufLoLoaded_[i] = false;
      bufHiLoaded_[i] = false;
    }
    signature_[0] = 0x1E;
    signature_[1] = 0x93;
    signature_[2] = 0x0C;
    fuse_[0] = fuse_[1] = fuse_[2] = 0xFF;
  }

  void attach() {
    hosthal::setPinObserver(&FakeHvspTarget::observerThunk, this);
    hosthal::setPinReadObserver(&FakeHvspTarget::readThunk, this);
    sciHigh_ = (hosthal::portReg(sci_.port) & sci_.mask) != 0;
    inTransfer_ = false;
    pulseIndex_ = 0;
    sciPulse_ = 0;
    hosthal::driveExternal(sdo_.port, sdo_.mask, sdo_.mask);  // ready high
  }

  // ATtiny15L mode: 16 SCI pulses per logical HVSP clock bit (datasheet
  // 1187H Table 26/Figure 31: SDI/SII valid before 8th rising edge, SDO
  // valid after 9th rising edge). Default 1 = standard HVSP PHY.
  void setSciPulsesPerBit(uint8_t pulses) {
    sciPulsesPerBit_ = pulses ? pulses : 1;
  }

  // ---- target memory / configuration ----
  void setFlashWord(uint16_t wordAddr, uint8_t lo, uint8_t hi) {
    flashLo_[wordAddr] = lo;
    flashHi_[wordAddr] = hi;
  }
  void setFlashByte(uint32_t byteAddr, uint8_t v) {
    uint16_t w = (uint16_t)(byteAddr >> 1);
    if (byteAddr & 1) {
      flashHi_[w] = v;
    } else {
      flashLo_[w] = v;
    }
  }
  uint8_t flashByte(uint32_t byteAddr) const {
    uint16_t w = (uint16_t)(byteAddr >> 1);
    if (byteAddr & 1) {
      std::map<uint16_t, uint8_t>::const_iterator it = flashHi_.find(w);
      return it == flashHi_.end() ? 0xFF : it->second;
    }
    std::map<uint16_t, uint8_t>::const_iterator it = flashLo_.find(w);
    return it == flashLo_.end() ? 0xFF : it->second;
  }
  void setEeprom(uint16_t addr, uint8_t v) { eeprom_[addr] = v; }
  uint8_t eeprom(uint16_t addr) const {
    std::map<uint16_t, uint8_t>::const_iterator it = eeprom_.find(addr);
    return it == eeprom_.end() ? 0xFF : it->second;
  }
  void setFuse(uint8_t idx, uint8_t v) {
    if (idx < 3) fuse_[idx] = v;
  }
  uint8_t fuse(uint8_t idx) const { return idx < 3 ? fuse_[idx] : 0xFF; }
  void setLock(uint8_t v) { lock_ = v; }
  uint8_t lock() const { return lock_; }
  void setSignature(uint8_t idx, uint8_t v) {
    if (idx < 3) signature_[idx] = v;
  }
  void setOsccal(uint8_t v) { osccal_ = v; }
  uint8_t osccal() const { return osccal_; }

  void setBusyPolls(int polls) { busyPolls_ = polls; }
  void setBusyForever(bool forever) { busyForever_ = forever; }

  // ---- observations ----
  const std::vector<Xfer>& transfers() const { return transfers_; }
  int transferCount() const { return (int)transfers_.size(); }
  int framingErrors() const { return framingErrors_; }
  int pollReads() const { return pollReads_; }
  int busyTriggers() const { return busyTriggers_; }
  int chipEraseCount() const { return chipEraseCount_; }
  int flashPageWrites() const { return flashPageWrites_; }
  int flashWordWrites() const { return flashWordWrites_; }
  int eepromPageWrites() const { return eepromPageWrites_; }
  int eepromByteWrites() const { return eepromByteWrites_; }
  int fuseWrites() const { return fuseWrites_; }
  int lockWrites() const { return lockWrites_; }
  int busyPollRemaining() const { return busyPollRemaining_; }
  int sciPulses() const { return sciPulses_; }

  void clearLog() {
    transfers_.clear();
    framingErrors_ = 0;
    pollReads_ = 0;
    busyTriggers_ = 0;
    chipEraseCount_ = 0;
    flashPageWrites_ = 0;
    flashWordWrites_ = 0;
    eepromPageWrites_ = 0;
    eepromByteWrites_ = 0;
    fuseWrites_ = 0;
    lockWrites_ = 0;
    sciPulses_ = 0;
  }

 private:
  struct Pin {
    uint8_t port;
    uint8_t mask;
  };
  static Pin pinOf(uint8_t logicalPin) {
    Pin p;
    p.port = 0xFF;
    p.mask = 0;
    frontendLogicalPin(logicalPin, p.port, p.mask);
    return p;
  }
  static void observerThunk(void* ctx, uint8_t port, bool isDdr,
                            uint8_t value) {
    (void)isDdr;
    (void)value;
    static_cast<FakeHvspTarget*>(ctx)->onWrite(port);
  }
  static void readThunk(void* ctx, uint8_t port) {
    static_cast<FakeHvspTarget*>(ctx)->onRead(port);
  }

  void onWrite(uint8_t port);
  void onClockRise();
  void onRead(uint8_t port);
  void processTransfer();
  void preloadLow();
  void preloadHigh();
  void commitFlashPage();
  void commitFlashWord();
  void commitEepromPage();
  void commitFuseLock(uint8_t i2, uint8_t i3);
  void clearPageBuffers();
  void triggerBusy();
  void driveReadyLevel() {
    const bool low = busyForever_ || busyPollRemaining_ > 0;
    hosthal::driveExternal(sdo_.port, sdo_.mask, low ? 0 : sdo_.mask);
  }

  Pin sci_, sdi_, sii_, sdo_;
  bool sciHigh_ = false;
  bool inTransfer_ = false;
  int pulseIndex_ = 0;
  uint8_t sciPulse_ = 0;
  uint8_t sciPulsesPerBit_ = 1;
  int sciPulses_ = 0;
  uint8_t instr_ = 0;
  uint8_t data_ = 0;
  uint8_t sdoOut_ = 0xFF;
  int framingErrors_ = 0;

  // Config / persistent target state.
  int busyPolls_ = 0;
  bool busyForever_ = false;
  std::map<uint16_t, uint8_t> flashLo_;
  std::map<uint16_t, uint8_t> flashHi_;
  std::map<uint16_t, uint8_t> eeprom_;
  uint8_t fuse_[3];
  uint8_t lock_ = 0xFF;
  uint8_t signature_[3];
  uint8_t osccal_ = 0x9F;

  // Page buffers / latches.
  uint8_t bufLo_[256];
  uint8_t bufHi_[256];
  bool bufLoLoaded_[256];
  bool bufHiLoaded_[256];
  std::map<uint16_t, uint8_t> eepBuf_;
  uint8_t cmd_ = 0;
  uint8_t addrLow_ = 0;
  uint8_t addrHigh_ = 0;
  uint8_t dataLow_ = 0;
  uint8_t dataHigh_ = 0;
  bool lastWas2C_ = false;
  bool lastWas1C_ = false;
  bool lastWas64_ = false;
  bool lastWas74_ = false;
  bool pageCommitArmed_ = false;
  bool havePendingI2_ = false;
  uint8_t pendingI2_ = 0;

  // Observations / poll state.
  int busyPollRemaining_ = 0;
  int pollReads_ = 0;
  int busyTriggers_ = 0;
  int chipEraseCount_ = 0;
  int flashPageWrites_ = 0;
  int flashWordWrites_ = 0;
  int eepromPageWrites_ = 0;
  int eepromByteWrites_ = 0;
  int fuseWrites_ = 0;
  int lockWrites_ = 0;
  std::vector<Xfer> transfers_;
};

inline void FakeHvspTarget::onWrite(uint8_t port) {
  if (port != sci_.port) return;
  const uint8_t out = hosthal::portReg(port);
  const bool high = (out & sci_.mask) != 0;
  if (high && !sciHigh_) onClockRise();
  sciHigh_ = high;
}

inline void FakeHvspTarget::onClockRise() {
  if (!inTransfer_) {
    inTransfer_ = true;
    pulseIndex_ = 0;
    sciPulse_ = 0;
    instr_ = 0;
    data_ = 0;
  }
  sciPulses_++;
  const uint8_t siiOut = hosthal::portReg(sii_.port);
  const uint8_t sdiOut = hosthal::portReg(sdi_.port);
  const bool bSii = (siiOut & sii_.mask) != 0;
  const bool bSdi = (sdiOut & sdi_.mask) != 0;
  if (sciPulsesPerBit_ == 1) {
    if (pulseIndex_ == 0) {
      if (bSii || bSdi) framingErrors_++;  // leading zero expected
    } else if (pulseIndex_ <= 8) {
      instr_ = (uint8_t)((instr_ << 1) | (bSii ? 1 : 0));
      data_ = (uint8_t)((data_ << 1) | (bSdi ? 1 : 0));
    } else {
      if (bSii || bSdi) framingErrors_++;  // two stop zero bits expected
    }
    if (pulseIndex_ <= 7) {
      const bool bit = ((sdoOut_ >> (7 - pulseIndex_)) & 1) != 0;
      hosthal::driveExternal(sdo_.port, sdo_.mask, bit ? sdo_.mask : 0);
    }
    pulseIndex_++;
    if (pulseIndex_ == 11) {
      processTransfer();
      inTransfer_ = false;
      pulseIndex_ = 0;
      driveReadyLevel();
    }
    return;
  }

  // Multi-pulse SCI mode (ATtiny15L, 16 pulses per logical HVSP bit):
  // inputs latched on the 8th rising edge, SDO valid after the 9th edge.
  sciPulse_++;
  if (sciPulse_ == 8) {
    if (pulseIndex_ == 0) {
      if (bSii || bSdi) framingErrors_++;
    } else if (pulseIndex_ <= 8) {
      instr_ = (uint8_t)((instr_ << 1) | (bSii ? 1 : 0));
      data_ = (uint8_t)((data_ << 1) | (bSdi ? 1 : 0));
    } else {
      if (bSii || bSdi) framingErrors_++;
    }
  }
  if (sciPulse_ == 9 && pulseIndex_ <= 7) {
    const bool bit = ((sdoOut_ >> (7 - pulseIndex_)) & 1) != 0;
    hosthal::driveExternal(sdo_.port, sdo_.mask, bit ? sdo_.mask : 0);
  }
  if (sciPulse_ >= sciPulsesPerBit_) {
    sciPulse_ = 0;
    pulseIndex_++;
    if (pulseIndex_ == 11) {
      processTransfer();
      inTransfer_ = false;
      pulseIndex_ = 0;
      driveReadyLevel();
    }
  }
}

inline void FakeHvspTarget::onRead(uint8_t port) {
  if (port != sdo_.port) return;
  if (inTransfer_) return;  // response bit driven by the clock edge
  pollReads_++;
  const bool low = busyForever_ || busyPollRemaining_ > 0;
  if (busyPollRemaining_ > 0) busyPollRemaining_--;
  hosthal::driveExternal(sdo_.port, sdo_.mask, low ? 0 : sdo_.mask);
}

inline void FakeHvspTarget::clearPageBuffers() {
  for (int i = 0; i < 256; i++) {
    bufLo_[i] = 0xFF;
    bufHi_[i] = 0xFF;
    bufLoLoaded_[i] = false;
    bufHiLoaded_[i] = false;
  }
  eepBuf_.clear();
}

inline void FakeHvspTarget::triggerBusy() {
  busyTriggers_++;
  busyPollRemaining_ = busyForever_ ? 0 : busyPolls_;
  driveReadyLevel();
}

inline void FakeHvspTarget::preloadLow() {
  if (cmd_ == 0x02) {
    const uint16_t w = (uint16_t)((addrHigh_ << 8) | addrLow_);
    std::map<uint16_t, uint8_t>::const_iterator it = flashLo_.find(w);
    sdoOut_ = it == flashLo_.end() ? 0xFF : it->second;
  } else if (cmd_ == 0x03) {
    sdoOut_ = eeprom((uint16_t)((addrHigh_ << 8) | addrLow_));
  } else if (cmd_ == 0x04) {
    sdoOut_ = fuse_[0];
  } else if (cmd_ == 0x08) {
    sdoOut_ = addrLow_ < 3 ? signature_[addrLow_] : 0xFF;
  }
}

inline void FakeHvspTarget::preloadHigh() {
  if (cmd_ == 0x02) {
    const uint16_t w = (uint16_t)((addrHigh_ << 8) | addrLow_);
    std::map<uint16_t, uint8_t>::const_iterator it = flashHi_.find(w);
    sdoOut_ = it == flashHi_.end() ? 0xFF : it->second;
  } else if (cmd_ == 0x04) {
    sdoOut_ = lock_;
  } else if (cmd_ == 0x08) {
    sdoOut_ = osccal_;
  }
}

inline void FakeHvspTarget::commitFlashWord() {
  const uint8_t low = addrLow_;
  const uint16_t w = (uint16_t)((addrHigh_ << 8) | low);
  if (bufLoLoaded_[low]) {
    flashLo_[w] = bufLo_[low];
    bufLoLoaded_[low] = false;
  }
  if (bufHiLoaded_[low]) {
    flashHi_[w] = bufHi_[low];
    bufHiLoaded_[low] = false;
  }
  flashWordWrites_++;
  triggerBusy();
}

inline void FakeHvspTarget::commitFlashPage() {
  for (int i = 0; i < 256; i++) {
    if (!bufLoLoaded_[i] && !bufHiLoaded_[i]) continue;
    const uint16_t w = (uint16_t)((addrHigh_ << 8) | i);
    if (bufLoLoaded_[i]) flashLo_[w] = bufLo_[i];
    if (bufHiLoaded_[i]) flashHi_[w] = bufHi_[i];
    bufLoLoaded_[i] = false;
    bufHiLoaded_[i] = false;
  }
  flashPageWrites_++;
  triggerBusy();
}

inline void FakeHvspTarget::commitEepromPage() {
  for (std::map<uint16_t, uint8_t>::const_iterator it = eepBuf_.begin();
       it != eepBuf_.end(); ++it) {
    eeprom_[it->first] = it->second;
  }
  eepBuf_.clear();
  eepromPageWrites_++;
  triggerBusy();
}

inline void FakeHvspTarget::commitFuseLock(uint8_t i2, uint8_t i3) {
  if (cmd_ == 0x20) {
    lock_ = dataLow_;
    lockWrites_++;
    triggerBusy();
    return;
  }
  if (cmd_ == 0x40) {
    int idx = -1;
    if (i2 == 0x64 && i3 == 0x6C) {
      idx = 0;
    } else if (i2 == 0x74 && i3 == 0x7C) {
      idx = 1;
    } else if (i2 == 0x66 && i3 == 0x6E) {
      idx = 2;
    }
    if (idx >= 0) {
      fuse_[idx] = dataLow_;
      fuseWrites_++;
      triggerBusy();
    }
  }
}

inline void FakeHvspTarget::processTransfer() {
  const uint8_t instr = instr_;
  const uint8_t data = data_;
  transfers_.push_back(Xfer(data, instr));

  if (instr == 0x4C) {  // load command / no operation
    cmd_ = data;
    addrLow_ = 0;
    addrHigh_ = 0;
    dataLow_ = 0;
    dataHigh_ = 0;
    lastWas2C_ = lastWas1C_ = lastWas64_ = lastWas74_ = false;
    pageCommitArmed_ = false;
    havePendingI2_ = false;
    pendingI2_ = 0;
    if (data == 0x10 || data == 0x11) clearPageBuffers();
    return;
  }
  if (instr == 0x0C) {  // low address / word address
    addrLow_ = data;
    lastWas2C_ = lastWas1C_ = lastWas64_ = lastWas74_ = false;
    havePendingI2_ = false;
    return;
  }
  if (instr == 0x1C) {  // high address
    addrHigh_ = data;
    lastWas1C_ = true;
    lastWas2C_ = lastWas64_ = lastWas74_ = false;
    havePendingI2_ = false;
    return;
  }
  if (instr == 0x2C) {  // low data byte / page buffer load
    dataLow_ = data;
    lastWas2C_ = true;
    lastWas1C_ = lastWas64_ = lastWas74_ = false;
    havePendingI2_ = false;
    if (cmd_ == 0x10) {
      bufLo_[addrLow_] = data;
      bufLoLoaded_[addrLow_] = true;
    } else if (cmd_ == 0x11) {
      eepBuf_[(uint16_t)((addrHigh_ << 8) | addrLow_)] = data;
    }
    return;
  }
  if (instr == 0x3C) {  // flash high data byte
    dataHigh_ = data;
    lastWas2C_ = lastWas1C_ = lastWas64_ = lastWas74_ = false;
    havePendingI2_ = false;
    if (cmd_ == 0x10) {
      bufHi_[addrLow_] = data;
      bufHiLoaded_[addrLow_] = true;
    }
    return;
  }
  if (instr == 0x6D || instr == 0x7D) {  // latch markers
    lastWas2C_ = lastWas1C_ = lastWas64_ = lastWas74_ = false;
    return;
  }
  if (instr == 0x64) {
    if (cmd_ == 0x10 && lastWas1C_) pageCommitArmed_ = true;
    lastWas64_ = true;
    lastWas1C_ = false;
    lastWas74_ = false;
    if (cmd_ == 0x40 || cmd_ == 0x20) {
      pendingI2_ = 0x64;
      havePendingI2_ = true;
    }
    return;
  }
  if (instr == 0x74) {
    lastWas74_ = true;
    lastWas2C_ = lastWas1C_ = lastWas64_ = false;
    if (cmd_ == 0x40) {
      pendingI2_ = 0x74;
      havePendingI2_ = true;
    }
    return;
  }
  if (instr == 0x66) {
    lastWas2C_ = lastWas1C_ = lastWas64_ = lastWas74_ = false;
    if (cmd_ == 0x40) {
      pendingI2_ = 0x66;
      havePendingI2_ = true;
    }
    return;
  }
  if (instr == 0x6C) {
    if (cmd_ == 0x80 && lastWas64_) {  // chip erase: memory + lock, fuses kept
      flashLo_.clear();
      flashHi_.clear();
      eeprom_.clear();
      clearPageBuffers();
      lock_ = 0xFF;
      chipEraseCount_++;
      triggerBusy();
    } else if (cmd_ == 0x10 && lastWas64_) {
      if (pageCommitArmed_) {
        commitFlashPage();
        pageCommitArmed_ = false;
      }
    } else if (cmd_ == 0x11 && lastWas64_) {
      if (lastWas2C_ && !pageCommitArmed_) {  // byte mode immediate write
        eeprom_[(uint16_t)((addrHigh_ << 8) | addrLow_)] = dataLow_;
        eepromByteWrites_++;
        lastWas2C_ = false;
        triggerBusy();
      } else {  // page mode commit
        commitEepromPage();
        pageCommitArmed_ = false;
      }
    } else if ((cmd_ == 0x40 || cmd_ == 0x20) && havePendingI2_ &&
               pendingI2_ == 0x64) {
      commitFuseLock(0x64, 0x6C);
      havePendingI2_ = false;
    }
    lastWas64_ = false;
    return;
  }
  if (instr == 0x7C) {
    if (cmd_ == 0x10 && lastWas74_) {  // word-mode high byte write
      commitFlashWord();
      lastWas74_ = false;
    } else if (cmd_ == 0x40 && havePendingI2_ && pendingI2_ == 0x74) {
      commitFuseLock(0x74, 0x7C);
      havePendingI2_ = false;
    }
    lastWas74_ = false;
    return;
  }
  if (instr == 0x6E) {
    if (cmd_ == 0x40 && havePendingI2_ && pendingI2_ == 0x66) {
      commitFuseLock(0x66, 0x6E);
      havePendingI2_ = false;
    }
    lastWas2C_ = lastWas1C_ = lastWas64_ = lastWas74_ = false;
    return;
  }
  if (instr == 0x68) {  // preload low byte / fuse low / signature byte
    preloadLow();
    lastWas2C_ = lastWas1C_ = lastWas64_ = lastWas74_ = false;
    havePendingI2_ = false;
    return;
  }
  if (instr == 0x78) {  // preload high byte / lock / OSCCAL
    preloadHigh();
    lastWas2C_ = lastWas1C_ = lastWas64_ = lastWas74_ = false;
    havePendingI2_ = false;
    return;
  }
  if (instr == 0x7A) {  // preload fuse high
    if (cmd_ == 0x04) sdoOut_ = fuse_[1];
    lastWas2C_ = lastWas1C_ = lastWas64_ = lastWas74_ = false;
    return;
  }
  if (instr == 0x6A) {  // preload fuse extended
    if (cmd_ == 0x04) sdoOut_ = fuse_[2];
    lastWas2C_ = lastWas1C_ = lastWas64_ = lastWas74_ = false;
    return;
  }
  lastWas2C_ = lastWas1C_ = lastWas64_ = lastWas74_ = false;
}
