/*
  fake_debugwire_target.h
  Host-side bit-level fake classic-AVR debugWIRE target on the frontend
  DEBUGWIRE_PIN_DATA logical pin (shield IDC06 RESET J9 pin 5 = logical 44/PB4 via 4053, bare D2/PE4
  logical 39). Models the single-wire open-drain RESET/dW line (target only
  sinks low / releases high via the host HAL's external-drive input), 8N1
  asynchronous serial at target-clock/128, BREAK + 0x55 auto-baud response,
  debugWIRE wire commands (0x06 disable, 0xF3 ID, D0/D1/D2, C2 modes, GO,
  0x23/0x33 single-step execution), CPU registers r0..r31, SRAM, flash/SRAM/
  EEPROM memory, IN/OUT DWDR data exchange, LPM/ELPM/ADIW/SPM page programming
  with optional 24-bit RAMPZ addressing, EEPROM register/EECR handshake, and
  error/edge injection. DWEN fuse and
  RESET/ISP recovery after 0x06 are modelled (two-stage leave: 0x06 restores
  RESET/ISP until the next power cycle while DWEN remains programmed).

  Protocol facts follow the avrdude pickit5_lut_dw.c wire sequences and AVR
  datasheets; see docs/fake-target-spec.md.
*/

#pragma once

#include <algorithm>
#include <cstring>
#include <deque>
#include <map>
#include <vector>

#include "V2commands.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "targets/prog_device_db.h"

class FakeDebugWireTarget {
 public:
  FakeDebugWireTarget() {
    data_ = pinOf(DEBUGWIRE_PIN_DATA);
    vcc_ = pinOf(XPROG_PIN_VCC);
    std::memset(regs_, 0, sizeof(regs_));
  }

  void attach() {
    hosthal::setPinObserver(&FakeDebugWireTarget::pinThunk, this);
    hosthal::setPinReadObserver(&FakeDebugWireTarget::readThunk, this);
    hosthal::setTimeObserver(&FakeDebugWireTarget::timeThunk, this);
  }

  // ---- configuration ----
  void setBitUs(uint8_t bitUs) { bitUs_ = bitUs; }
  // EEPROM busy/ready model: each EEPE trigger stays busy for busyUs of
  // virtual time (0 = ready immediately); stuckBusy never clears EEPE.
  void setEepromBusyUs(uint32_t busyUs) { eepromBusyUs_ = busyUs; }
  void setEepromStuckBusy(bool v) { eepromStuckBusy_ = v; }
  void setSignature(uint8_t s0, uint8_t s1, uint8_t s2) {
    sig_[0] = s0; sig_[1] = s1; sig_[2] = s2;
  }
  void setDwenFuse(bool programmed) { dwenFuse_ = programmed; }
  void setFlashPageSize(uint16_t bytes) { flashPageSize_ = bytes; }
  void setIoAddrs(uint8_t dwdr, uint8_t spmcsr, uint8_t eearh, uint8_t eearl,
                  uint8_t eecr, uint8_t eedr) {
    dwdrAddr_ = dwdr; spmcsrAddr_ = spmcsr;
    eearh_ = eearh; eearl_ = eearl; eecr_ = eecr; eedrAddr_ = eedr;
  }
  // RAMPZ I/O address (0 = RAMPZ absent/disabled, matching the default host
  // DW_RAMPZ_ADDR=0; tests for >64 KiB set it, e.g. 0x3B on ATmega128/2560).
  void setRampzAddr(uint8_t addr) { rampzAddr_ = addr; }
  void applyDevice(const ProgDebugWireDevice& d) {
    setSignature(d.sig[0], d.sig[1], d.sig[2]);
    flashPageSize_ = d.flashPage;
    dwdrAddr_ = d.dwdrAddr;
    spmcsrAddr_ = d.spmcsrAddr;
    eearh_ = d.eearhAddr;
    eearl_ = d.eearlAddr;
    eecr_ = d.eecrAddr;
    eedrAddr_ = d.eedrAddr;
    rampzAddr_ = d.rampzAddr;
  }
  // Error/edge injection.
  void setNeverRespond(bool v) { neverRespond_ = v; }
  void setWrongSyncByte(bool v) { wrongSync_ = v; }
  void setHoldLineLow(bool v) { holdLow_ = v; }
  void corruptNextStop() { corruptStop_ = true; }
  void corruptNextBit() { corruptBit_ = true; }
  void dropNextResponse() { dropNext_ = true; }
  void powerCycle() {
    // Power-on with DWEN programmed re-enters debugWIRE; clearing DWEN
    // requires ISP access after 0x06 followed by a power cycle.
    debugWireActive_ = dwenFuse_;
    resetUsable_ = !dwenFuse_;
    ispUsable_ = !dwenFuse_ ? true : false;
    resetLinkState();
    rampz_ = 0;
  }
  void clearDwenFuseViaIsp() {
    if (ispUsable_) { dwenFuse_ = false; }
  }
  void clearDebugWireOnReset() { resetLinkState(); }

  // ---- memory setup/observation ----
  void setFlash(uint32_t addr, const std::vector<uint8_t>& bytes) {
    for (size_t i = 0; i < bytes.size(); i++) flash_[addr + (uint32_t)i] = bytes[i];
  }
  uint8_t flash(uint32_t addr) const {
    std::map<uint32_t, uint8_t>::const_iterator it = flash_.find(addr);
    return it == flash_.end() ? 0xFF : it->second;
  }
  void setEeprom(uint16_t addr, uint8_t v) { eeprom_[addr] = v; }
  uint8_t eeprom(uint16_t addr) const {
    std::map<uint16_t, uint8_t>::const_iterator it = eeprom_.find(addr);
    return it == eeprom_.end() ? 0xFF : it->second;
  }
  void setSram(uint16_t addr, uint8_t v) { sram_[addr] = v; }
  uint8_t sram(uint16_t addr) const {
    std::map<uint16_t, uint8_t>::const_iterator it = sram_.find(addr);
    return it == sram_.end() ? 0 : it->second;
  }
  uint8_t reg(uint8_t i) const { return i < 32 ? regs_[i] : 0; }
  void setSreg(uint8_t v) { sreg_ = v; }
  uint8_t sreg() const { return sreg_; }
  uint16_t pc() const { return pc_; }
  uint16_t hwbp() const { return bp_; }
  bool running() const { return running_; }
  uint8_t stopCause() const { return stopCause_; }
  uint8_t rampz() const { return rampz_; }

  // ---- observations ----
  int breakCount() const { return breakCount_; }
  int sync33Count() const { return sync33Count_; }
  int rxByteCount() const { return (int)received_.size(); }
  const std::vector<uint8_t>& received() const { return received_; }
  bool debugWireActive() const { return debugWireActive_; }
  bool resetUsable() const { return resetUsable_; }
  bool ispUsable() const { return ispUsable_; }
  bool resetLinkStateAfterDisable() const { return resetLinkState_; }
  bool dwenFuse() const { return dwenFuse_; }
  bool vccEverDriven() const { return vccEverDriven_; }
  bool hostDroveHighOnDw() const { return hostDriveHigh_; }
  int spmCount() const { return spmCount_; }
  int flashPageEraseCount() const { return flashPageEraseCount_; }
  int flashPageWriteCount() const { return flashPageWriteCount_; }
  int lpmCount() const { return lpmCount_; }
  int elpmCount() const { return elpmCount_; }
  int rampzWriteCount() const { return rampzWriteCount_; }
  uint32_t lastSpmAddr() const { return lastSpmAddr_; }
  int eepromWriteCount() const { return eepromWriteCount_; }
  int eepromMissingEempeCount() const { return eepromMissingEempe_; }
  bool lastDisableSent() const { return lastDisableSent_; }
  int corruptedResponses() const { return corruptedResponses_; }

 private:
  struct Pin {
    uint8_t port;
    uint8_t mask;
  };
  struct TxSeg {
    uint64_t startUs;
    uint64_t endUs;
    bool low;
  };
  enum State { S_CMD, S_C2_MODE, S_D_HI, S_D_LO };
  enum DataKind { DK_NONE, DK_REG_WRITE, DK_SRAM_WRITE };

  static Pin pinOf(uint8_t lp) {
    Pin p;
    p.port = 0xFF;
    p.mask = 0;
    frontendLogicalPin(lp, p.port, p.mask);
    return p;
  }
  static void pinThunk(void* ctx, uint8_t port, bool isDdr, uint8_t value) {
    (void)isDdr; (void)value;
    static_cast<FakeDebugWireTarget*>(ctx)->onPin(port);
  }
  static void readThunk(void* ctx, uint8_t port) {
    static_cast<FakeDebugWireTarget*>(ctx)->onPinRead(port);
  }
  static void timeThunk(void* ctx, uint64_t nowUs) {
    static_cast<FakeDebugWireTarget*>(ctx)->onTime(nowUs);
  }

  bool hostDrivesLow() const {
    if (data_.port == 0xFF) return false;
    const uint8_t ddr = hosthal::ddrReg(data_.port);
    const uint8_t port = hosthal::portReg(data_.port);
    return (ddr & data_.mask) != 0 && (port & data_.mask) == 0;
  }
  bool hostDrivesHigh() const {
    if (data_.port == 0xFF) return false;
    const uint8_t ddr = hosthal::ddrReg(data_.port);
    const uint8_t port = hosthal::portReg(data_.port);
    return (ddr & data_.mask) != 0 && (port & data_.mask) != 0;
  }

  void onPin(uint8_t port) {
    if (vcc_.port != 0xFF && port == vcc_.port) {
      if ((hosthal::ddrReg(port) & vcc_.mask) != 0) vccEverDriven_ = true;
    }
    if (data_.port == 0xFF || port != data_.port) return;
    if (hostDrivesHigh()) hostDriveHigh_ = true;
    const uint64_t now = hosthal::nowUs();
    processHostEdge(now);
    updateExternal(now);
  }
  void onPinRead(uint8_t port) {
    if (data_.port != 0xFF && port == data_.port) {
      updateExternal(hosthal::nowUs());
    }
  }
  void onTime(uint64_t now) {
    processHostTime(now);
    simulateRun(now);
    updateExternal(now);
  }

  // ---- target TX scheduler (absolute-time segments) ----
  void appendSeg(uint64_t start, uint32_t durUs, bool low,
                 uint64_t& endOut) {
    TxSeg s;
    s.startUs = start;
    s.endUs = start + durUs;
    s.low = low;
    tx_.push_back(s);
    endOut = s.endUs;
  }
  uint64_t nextTxStart(uint64_t now, uint32_t idleUs) {
    uint64_t s = now + idleUs;
    if (txEnd_ > s) s = txEnd_;
    return s;
  }
  void appendByteBits(uint64_t& t, uint8_t b) {
    uint64_t e = t;
    appendSeg(t, bitUs_, true, e);  // start bit low
    t = e;
    for (uint8_t i = 0; i < 8; i++) {
      appendSeg(t, bitUs_, ((b >> i) & 1) == 0, e);
      t = e;
    }
    appendSeg(t, bitUs_, false, e);  // stop bit high
    t = e;
  }
  void queueResponseBytes(const std::vector<uint8_t>& bytes, uint64_t now) {
    if (neverRespond_ || !debugWireActive_ || bytes.empty()) return;
    if (dropNext_) { dropNext_ = false; return; }
    // Handle either corruption flag by tagging the first byte below.
    bool stopCorrupt = corruptStop_;
    bool bitCorrupt = corruptBit_;
    uint64_t t = tx_.empty() ? nextTxStart(now, bitUs_) : txEnd_;
    for (size_t i = 0; i < bytes.size(); i++) {
      uint64_t e = t;
      if (i == 0 && (stopCorrupt || bitCorrupt)) {
        corruptedResponses_++;
        if (stopCorrupt) corruptStop_ = false;
        if (bitCorrupt) corruptBit_ = false;
        appendSeg(t, bitUs_, true, e); t = e;
        const uint8_t data = bitCorrupt ? (uint8_t)(bytes[i] ^ 0x04) : bytes[i];
        for (uint8_t b = 0; b < 8; b++) {
          appendSeg(t, bitUs_, ((data >> b) & 1) == 0, e); t = e;
        }
        appendSeg(t, bitUs_, stopCorrupt, e); t = e;
      } else {
        appendByteBits(t, bytes[i]);
      }
    }
    txEnd_ = t;
  }
  void queueBreakAndSync(uint64_t now) {
    if (neverRespond_ || !debugWireActive_) return;
    uint64_t t = nextTxStart(now, bitUs_);
    uint64_t e = t;
    // BREAK low (12 bit times), then idle high (2 bit times), then 0x55.
    appendSeg(t, (uint32_t)bitUs_ * 12u, true, e); t = e;
    appendSeg(t, (uint32_t)bitUs_ * 2u, false, e); t = e;
    appendByteBits(t, 0x55);
    txEnd_ = t;
  }
  void advanceTx(uint64_t now) {
    while (!tx_.empty() && now >= tx_.front().endUs) tx_.pop_front();
  }
  bool targetDrivesLow(uint64_t now) {
    advanceTx(now);
    if (tx_.empty()) return false;
    const TxSeg& s = tx_.front();
    return now >= s.startUs && now < s.endUs && s.low;
  }
  void updateExternal(uint64_t now) {
    if (data_.port == 0xFF) return;
    const bool hostLow = hostDrivesLow();
    const bool targetLow = holdLow_ || targetDrivesLow(now);
    const bool low = hostLow || targetLow;
    if (low) hosthal::driveExternal(data_.port, data_.mask, 0);
    else hosthal::driveExternal(data_.port, data_.mask, data_.mask);
  }

  // ---- target RX from host open-drain TX ----
  void processHostEdge(uint64_t now) {
    const bool low = hostDrivesLow();
    if (low && !prevHostLow_) {
      lowStart_ = now;
      lowStable_ = true;
      if (debugWireActive_ && !rxActive_ && !breakDetected_) {
        rxActive_ = true;
        rxStart_ = now;
        rxBitIndex_ = 0;
        rxData_ = 0;
        rxNextSample_ = now + bitUs_ + bitUs_ / 2;
      }
    } else if (!low && prevHostLow_) {
      lowStable_ = false;
      if (breakDetected_) {
        breakDetected_ = false;
        rxActive_ = false;
        handleBreakRelease(now);
      }
    }
    prevHostLow_ = low;
  }
  void processHostTime(uint64_t now) {
    if (lowStable_ && hostDrivesLow() && !breakDetected_) {
      if (now - lowStart_ >= (uint64_t)bitUs_ * 12u) {
        breakDetected_ = true;
        rxActive_ = false;
      }
    }
    if (breakDetected_ && !hostDrivesLow()) {
      breakDetected_ = false;
      handleBreakRelease(now);
    }
    while (rxActive_ && now >= rxNextSample_) {
      const bool lineLow = hostDrivesLow();
      if (rxBitIndex_ < 8) {
        if (!lineLow) rxData_ |= (uint8_t)(1u << rxBitIndex_);
        rxBitIndex_++;
        rxNextSample_ += bitUs_;
      } else {
        const bool stopHigh = !lineLow;
        rxActive_ = false;
        if (stopHigh) handleHostByte(rxData_, now);
        // Framing errors on host->target are not used by tests; ignore.
      }
    }
  }
  void handleBreakRelease(uint64_t now) {
    if (!debugWireActive_) return;
    breakCount_++;
    if (neverRespond_) return;
    if (running_) {  // host BREAK stops a running CPU: target sends BREAK+0x55
      running_ = false;
      afterStop_ = true;
      stopCause_ = 0;
      if (wrongSync_) {
        std::vector<uint8_t> bad;
        bad.push_back(0xAA);
        queueResponseBytes(bad, now);
      } else {
        queueBreakAndSync(now);
      }
      return;
    }
    afterStop_ = true;
    if (wrongSync_) {
      std::vector<uint8_t> bad;
      bad.push_back(0xAA);
      queueResponseBytes(bad, now);
      return;
    }
    std::vector<uint8_t> sync;
    sync.push_back(0x55);
    queueResponseBytes(sync, now);
  }

  uint16_t zPtr() const { return (uint16_t)(regs_[30] | (regs_[31] << 8)); }
  void setZ(uint16_t z) { regs_[30] = (uint8_t)z; regs_[31] = (uint8_t)(z >> 8); }

  uint8_t readFlashByte(uint32_t a) const {
    std::map<uint32_t, uint8_t>::const_iterator it = flash_.find(a);
    return it == flash_.end() ? 0xFF : it->second;
  }
  void writeFlashByte(uint32_t a, uint8_t v) { flash_[a] = v; }
  uint8_t readEepromByte(uint16_t a) const {
    std::map<uint16_t, uint8_t>::const_iterator it = eeprom_.find(a);
    return it == eeprom_.end() ? 0xFF : it->second;
  }
  bool eepromBusy(uint64_t nowUs) const {
    if (eepromStuckBusy_) return true;
    return eepromBusyUs_ != 0 && nowUs < eepromReadyAtUs_;
  }
  uint8_t eecrRead(uint64_t nowUs) const {
    uint8_t v = (uint8_t)(eecrValue_ & ~0x06u);
    if (eepromBusy(nowUs)) v |= 0x02u;
    if (eempeLatched_) v |= 0x04u;
    return v;
  }
  void handleEecr(uint8_t v, uint64_t nowUs) {
    if (v & 0x04) eempeLatched_ = true;
    if (v & 0x02) {
      if (!eempeLatched_) eepromMissingEempe_++;
      const uint8_t mode = (uint8_t)((v >> 4) & 0x03u);
      if (mode == 0) {  // EEPM=00 atomic erase+write
        eeprom_[eeAddr_] = eedr_;
      } else if (mode == 1) {  // EEPM=01 erase only
        eeprom_[eeAddr_] = 0xFF;
      } else if (mode == 2) {  // EEPM=10 write only (bits only 1->0)
        eeprom_[eeAddr_] = (uint8_t)(readEepromByte(eeAddr_) & eedr_);
      }  // EEPM=11 reserved/flush: no array change
      eepromWriteCount_++;
      eempeLatched_ = false;
      eecrValue_ = (uint8_t)(v & ~0x02u);
      if (eepromBusyUs_ != 0) eepromReadyAtUs_ = nowUs + eepromBusyUs_;
    } else {
      eecrValue_ = v;
    }
  }
  uint16_t flashWord(uint16_t pc) const {
    const uint32_t a = (uint32_t)pc * 2u;
    return (uint16_t)(readFlashByte(a) | ((uint16_t)readFlashByte(a + 1) << 8));
  }
  bool stepFromFlash(uint64_t now) {
    const uint16_t w = flashWord(pc_);
    if (w == 0x9598) return false;  // BREAK: stop at this PC
    if (w == 0x0000) { pc_++; return true; }  // NOP
    if ((w & 0xF000u) == 0xC000u) {  // RJMP k
      int16_t k = (int16_t)(w & 0x0FFFu);
      if (k & 0x0800) k = (int16_t)(k | (int16_t)0xF000);
      pc_ = (uint16_t)(pc_ + 1 + k);
      return true;
    }
    executeInstruction(w, now);
    return true;
  }
  void stopRun(uint8_t cause, uint64_t now) {
    running_ = false;
    afterStop_ = true;
    stopCause_ = cause;
    queueBreakAndSync(now);
  }
  void simulateRun(uint64_t now) {
    if (!running_ || !debugWireActive_) return;
    if (runLastUs_ == 0 || now < runLastUs_) {
      runLastUs_ = now;
      return;
    }
    uint64_t budget = now - runLastUs_;
    runLastUs_ = now;
    if (budget > 512) budget = 512;  // bounded work per virtual-time step
    while (running_ && budget > 0) {
      if ((execConfig_ & 0x01u) && pc_ == bp_) {
        stopRun(2, now);  // hardware comparator match
        return;
      }
      if (!stepFromFlash(now)) {
        stopRun(1, now);  // software BREAK opcode
        return;
      }
      budget--;
    }
  }
  void handleSpm() {
    spmCount_++;
    if ((spmcsr_ & 0x01) == 0) return;
    // SPM uses RAMPZ:Z as a 24-bit byte address (RAMPZ is 0 when absent).
    const uint32_t spmAddr = ((uint32_t)rampz_ << 16) | zPtr();
    lastSpmAddr_ = spmAddr;
    const uint32_t pageMask = (uint32_t)flashPageSize_ - 1u;
    if (spmcsr_ & 0x02) {  // PGERS: erase page at RAMPZ:Z
      const uint32_t base = spmAddr & ~pageMask;
      for (uint32_t i = 0; i < flashPageSize_; i++) writeFlashByte(base + i, 0xFF);
      flashPageEraseCount_++;
    } else if (spmcsr_ & 0x04) {  // PGWRT: commit page buffer at RAMPZ:Z
      const uint32_t base = spmAddr & ~pageMask;
      for (std::map<uint32_t, uint16_t>::const_iterator it = pageBuf_.begin();
           it != pageBuf_.end(); ++it) {
        if ((it->first & ~pageMask) == base) {
          writeFlashByte(it->first, (uint8_t)(it->second & 0xFF));
          writeFlashByte(it->first + 1, (uint8_t)(it->second >> 8));
        }
      }
      pageBuf_.clear();
      flashPageWriteCount_++;
    } else if (spmcsr_ & 0x10) {  // RWWSRE: no state change
    } else {  // page buffer load: r1:r0 at word address RAMPZ:Z (bit0 ignored)
      pageBuf_[spmAddr & ~1u] = (uint16_t)(regs_[0] | ((uint16_t)regs_[1] << 8));
    }
  }
  void executeInstruction(uint16_t w, uint64_t now) {
    if ((w & 0xFF00) == 0x9600) {
      // ADIW r24/r26/r28/r30, K. Models the real AVR SREG flag update
      // (S,Z,N,V,C) so firmware/stub SREG preservation is testable; the
      // engine uses ADIW r30,2 to advance Z while filling the flash page.
      const uint8_t d = (uint8_t)((w >> 4) & 0x03);
      const uint16_t k = (uint16_t)(((w >> 2) & 0x30) | (w & 0x0F));
      const uint8_t lo = (uint8_t)(24 + d * 2);
      const uint16_t oldv =
          (uint16_t)(regs_[lo] | ((uint16_t)regs_[lo + 1] << 8));
      const uint32_t sum = (uint32_t)oldv + k;
      const uint16_t nv = (uint16_t)sum;
      regs_[lo] = (uint8_t)nv;
      regs_[lo + 1] = (uint8_t)(nv >> 8);
      const bool c = (sum > 0xFFFFu);
      const bool z = (nv == 0);
      const bool n = (nv & 0x8000u) != 0;
      const bool v = ((oldv & 0x8000u) == 0) && n;
      const bool sbit = n ^ v;
      uint8_t f = sreg_;
      f = (uint8_t)((f & ~0x1Fu) | (c ? 1u : 0u) | (z ? 2u : 0u) |
                    (n ? 4u : 0u) | (v ? 8u : 0u) | (sbit ? 16u : 0u));
      sreg_ = f;
      return;
    }
    if (w == 0x95E8) {  // SPM
      handleSpm();
      return;
    }
    if ((w & 0xFE0F) == 0x9005) {  // LPM Rd, Z+
      const uint8_t d = (uint8_t)((w >> 4) & 0x1F);
      const uint16_t z = zPtr();
      regs_[d] = readFlashByte(z);
      setZ((uint16_t)(z + 1));
      lpmCount_++;
      return;
    }
    if ((w & 0xFE0F) == 0x9007) {  // ELPM Rd, Z+ (RAMPZ:Z byte address)
      const uint8_t d = (uint8_t)((w >> 4) & 0x1F);
      const uint16_t z = zPtr();
      const uint32_t a = ((uint32_t)rampz_ << 16) | z;
      regs_[d] = readFlashByte(a);
      setZ((uint16_t)(z + 1));
      elpmCount_++;
      return;
    }
    if ((w & 0xF800) == 0xB000) {  // IN Rd, A
      const uint8_t a = (uint8_t)(((w >> 5) & 0x30) | (w & 0x0F));
      const uint8_t d = (uint8_t)((w >> 4) & 0x1F);
      if (a == dwdrAddr_) {
        expectDwdrInReg_ = (int8_t)d;
      } else if (a == eedrAddr_) {
        regs_[d] = readEepromByte(eeAddr_);
      } else if (a == eecr_) {
        regs_[d] = eecrRead(now);
      } else if (a == 0x3F) {  // SREG I/O address
        regs_[d] = sreg_;
      } else if (rampzAddr_ != 0 && a == rampzAddr_) {
        regs_[d] = rampz_;
      } else {
        regs_[d] = 0;
      }
      return;
    }
    if (w == 0x0000) {  // NOP executes and advances PC (offline D2/0x23)
      pc_ = (uint16_t)(pc_ + 1);
      afterStop_ = true;
      return;
    }
    if ((w & 0xF000) == 0xC000) {  // RJMP k
      int16_t k = (int16_t)(w & 0x0FFF);
      if (k & 0x0800) k = (int16_t)(k | (int16_t)0xF000);
      pc_ = (uint16_t)(pc_ + 1 + k);
      afterStop_ = true;
      return;
    }
    if ((w & 0xF800) == 0xB800) {  // OUT A, Rr
      const uint8_t a = (uint8_t)(((w >> 5) & 0x30) | (w & 0x0F));
      const uint8_t r = (uint8_t)((w >> 4) & 0x1F);
      if (a == dwdrAddr_) {
        std::vector<uint8_t> one;
        one.push_back(regs_[r]);
        queueResponseBytes(one, now);
      } else if (a == spmcsrAddr_) {
        spmcsr_ = regs_[r];
      } else if (a == eearh_) {
        eeAddr_ = (uint16_t)((eeAddr_ & 0x00FF) | ((uint16_t)regs_[r] << 8));
      } else if (a == eearl_) {
        eeAddr_ = (uint16_t)((eeAddr_ & 0xFF00) | regs_[r]);
      } else if (a == eedrAddr_) {
        eedr_ = regs_[r];
      } else if (a == eecr_) {
        handleEecr(regs_[r], now);
      } else if (a == 0x3F) {  // SREG I/O address
        sreg_ = regs_[r];
      } else if (rampzAddr_ != 0 && a == rampzAddr_) {
        rampz_ = regs_[r];
        rampzWriteCount_++;
      }
      return;
    }
  }

  void resetLinkState() {
    st_ = S_CMD;
    rxActive_ = false;
    breakDetected_ = false;
    prevHostLow_ = false;
    lowStable_ = false;
    pendingMode_ = 0xFF;
    expectDataCount_ = 0;
    expectDwdrInReg_ = -1;
    dataKind_ = DK_NONE;
    running_ = false;
    afterStop_ = false;
    stopCause_ = 0;
    execConfig_ = 0x60;
    runLastUs_ = 0;
    tx_.clear();
    txEnd_ = 0;
  }

  void handleHostByte(uint8_t b, uint64_t now) {
    if (!debugWireActive_) return;
    received_.push_back(b);
    if (expectDwdrInReg_ >= 0) {
      regs_[expectDwdrInReg_] = b;
      expectDwdrInReg_ = -1;
      return;
    }
    if (expectDataCount_ > 0) {
      if (dataKind_ == DK_REG_WRITE) {
        regs_[dataAddr_ & 0x1F] = b;
        dataAddr_++;
      } else if (dataKind_ == DK_SRAM_WRITE) {
        const uint16_t z = zPtr();
        sram_[z] = b;
        setZ((uint16_t)(z + 1));
      }
      expectDataCount_--;
      if (expectDataCount_ == 0) dataKind_ = DK_NONE;
      return;
    }
    switch (st_) {
      case S_C2_MODE:
        pendingMode_ = b;
        st_ = S_CMD;
        return;
      case S_D_HI:
        pendingDVal_ = (uint16_t)((uint16_t)b << 8);
        st_ = S_D_LO;
        return;
      case S_D_LO: {
        pendingDVal_ |= b;
        const uint8_t reg = pendingDReg_;
        if (reg == 0) {
          pc_ = pendingDVal_;
          d0_ = pendingDVal_;
          afterStop_ = false;  // D0 write sets PC directly (dwtk SetPC)
        } else if (reg == 1) {
          bp_ = pendingDVal_;
          d1_ = pendingDVal_;
        } else if (reg == 2) {
          instr_ = pendingDVal_;
        }
        st_ = S_CMD;
        return;
      }
      case S_CMD:
      default:
        break;
    }
    switch (b) {
      case 0x06:  // disable debugWIRE: RESET/ISP restored until power cycle
        lastDisableSent_ = true;
        debugWireActive_ = false;
        resetUsable_ = true;
        ispUsable_ = true;
        resetLinkState();
        resetLinkState_ = true;
        return;
      case 0x66:
        return;
      case 0xF3: {
        std::vector<uint8_t> rsp;
        rsp.push_back(sig_[2]);  // low signature byte first (see pickit5.c)
        rsp.push_back(sig_[1]);
        queueResponseBytes(rsp, now);
        return;
      }
      case 0xF0: {  // read PC: PC+1 after a break/stop, else raw word PC
        const uint16_t raw = (uint16_t)(pc_ + (afterStop_ ? 1u : 0u));
        afterStop_ = false;
        std::vector<uint8_t> rsp;
        rsp.push_back((uint8_t)(raw >> 8));
        rsp.push_back((uint8_t)raw);
        queueResponseBytes(rsp, now);
        return;
      }
      case 0xF1: {  // read hardware breakpoint register D1
        std::vector<uint8_t> rsp;
        rsp.push_back((uint8_t)(bp_ >> 8));
        rsp.push_back((uint8_t)bp_);
        queueResponseBytes(rsp, now);
        return;
      }
      case 0x07: {  // target reset: PC=0, stop, send BREAK+0x55
        pc_ = 0;
        running_ = false;
        afterStop_ = true;
        stopCause_ = 3;
        queueBreakAndSync(now);
        return;
      }
      case 0x40:
      case 0x41:
      case 0x60:
      case 0x61:
        execConfig_ = b;
        return;
      case 0x30: {  // GO: resume execution (with optional hardware comparator)
        if (running_) return;
        afterStop_ = false;
        stopCause_ = 0;
        if ((execConfig_ & 0x01u) && pc_ == bp_) {
          stopRun(2, now);
          return;
        }
        if (flashWord(pc_) == 0x9598) {
          stopRun(1, now);
          return;
        }
        running_ = true;
        runLastUs_ = now;
        return;
      }
      case 0x31: {  // single-step CPU at PC, then BREAK+0x55
        if (running_) return;
        if (flashWord(pc_) == 0x9598) {
          stopCause_ = 1;
        } else {
          stepFromFlash(now);
          stopCause_ = 0;
        }
        afterStop_ = true;
        running_ = false;
        queueBreakAndSync(now);
        return;
      }
      case 0xC2:
        st_ = S_C2_MODE;
        return;
      case 0xD0:
      case 0xD1:
      case 0xD2:
        pendingDReg_ = (uint8_t)(b & 0x03);
        st_ = S_D_HI;
        return;
      case 0x20: {  // GO in memory/register mode
        if (pendingMode_ == 5) {  // write registers [d0_, d1_)
          const uint16_t count = (d1_ >= d0_) ? (uint16_t)(d1_ - d0_) : 0;
          if (count > 32) { expectDataCount_ = 0; return; }
          dataKind_ = DK_REG_WRITE;
          dataAddr_ = (uint8_t)d0_;
          expectDataCount_ = (uint8_t)count;
        } else if (pendingMode_ == 1) {  // read registers
          const uint16_t count = (d1_ >= d0_) ? (uint16_t)(d1_ - d0_) : 0;
          std::vector<uint8_t> rsp;
          for (uint16_t i = 0; i < count && d0_ + i < 32; i++) {
            rsp.push_back(regs_[d0_ + i]);
          }
          queueResponseBytes(rsp, now);
        } else if (pendingMode_ == 0) {  // read SRAM (count = D1-D0-1)
          const uint16_t count = (d1_ > d0_) ? (uint16_t)(d1_ - d0_ - 1) : 0;
          std::vector<uint8_t> rsp;
          for (uint16_t i = 0; i < count; i++) {
            const uint16_t z = zPtr();
            rsp.push_back(sram_[z]);
            setZ((uint16_t)(z + 1));
          }
          queueResponseBytes(rsp, now);
        } else if (pendingMode_ == 4) {  // write SRAM (count = D1-D0-1)
          const uint16_t count = (d1_ > d0_) ? (uint16_t)(d1_ - d0_ - 1) : 0;
          dataKind_ = DK_SRAM_WRITE;
          expectDataCount_ = (uint8_t)std::min<uint16_t>(count, 255);
        }
        pendingMode_ = 0xFF;
        return;
      }
      case 0x23:
      case 0x33: {
        const uint8_t cmd = b;
        executeInstruction(instr_, now);
        afterStop_ = true;  // offline D2 instruction advances PC (F0=PC+1)
        if (cmd == 0x33) {
          sync33Count_++;
          queueBreakAndSync(now);
          afterStop_ = true;
        }
        return;
      }
      default:
        return;
    }
  }

  // ---- state ----
  Pin data_;
  Pin vcc_;
  uint8_t bitUs_ = 8;         // target clock/128 (16 MHz -> 8 us)
  bool dwenFuse_ = true;
  bool debugWireActive_ = true;
  bool resetLinkState_ = false;
  bool resetUsable_ = false;
  bool ispUsable_ = false;
  bool neverRespond_ = false;
  bool wrongSync_ = false;
  bool holdLow_ = false;
  bool corruptStop_ = false;
  bool corruptBit_ = false;
  bool dropNext_ = false;
  bool lastDisableSent_ = false;
  uint8_t sig_[3] = {0x1E, 0x95, 0x0F};
  uint16_t flashPageSize_ = 128;

  // Classic AVR I/O addresses (ATmega328P defaults; engine params match).
  uint8_t dwdrAddr_ = 0x31;
  uint8_t spmcsrAddr_ = 0x37;
  uint8_t eearh_ = 0x22;
  uint8_t eearl_ = 0x21;
  uint8_t eecr_ = 0x1F;
  uint8_t eedrAddr_ = 0x20;
  uint8_t rampzAddr_ = 0;  // disabled until setRampzAddr()
  uint8_t rampz_ = 0;

  uint8_t regs_[32];
  uint8_t sreg_ = 0;
  uint16_t pc_ = 0;
  uint16_t bp_ = 0;
  uint16_t instr_ = 0;
  uint16_t eeAddr_ = 0;
  uint8_t eedr_ = 0;
  uint8_t eecrValue_ = 0;
  uint8_t spmcsr_ = 0;
  bool eempeLatched_ = false;
  uint32_t eepromBusyUs_ = 0;
  bool eepromStuckBusy_ = false;
  uint64_t eepromReadyAtUs_ = 0;
  bool afterStop_ = false;
  bool running_ = false;
  uint8_t stopCause_ = 0;
  uint8_t execConfig_ = 0x60;
  uint64_t runLastUs_ = 0;
  std::map<uint32_t, uint8_t> flash_;
  std::map<uint32_t, uint16_t> pageBuf_;
  std::map<uint16_t, uint8_t> eeprom_;
  std::map<uint16_t, uint8_t> sram_;

  State st_ = S_CMD;
  uint8_t pendingMode_ = 0xFF;
  uint8_t pendingDReg_ = 0;
  uint16_t pendingDVal_ = 0;
  uint16_t d0_ = 0;
  uint16_t d1_ = 0;
  uint8_t expectDataCount_ = 0;
  DataKind dataKind_ = DK_NONE;
  uint8_t dataAddr_ = 0;
  int8_t expectDwdrInReg_ = -1;

  // Host RX (decoding host TX from open-drain drive state).
  bool prevHostLow_ = false;
  bool lowStable_ = false;
  bool rxActive_ = false;
  bool breakDetected_ = false;
  uint64_t lowStart_ = 0;
  uint64_t rxStart_ = 0;
  uint64_t rxNextSample_ = 0;
  uint8_t rxBitIndex_ = 0;
  uint8_t rxData_ = 0;

  // Target TX segments.
  std::deque<TxSeg> tx_;
  uint64_t txEnd_ = 0;

  // Observations.
  int breakCount_ = 0;
  int sync33Count_ = 0;
  int spmCount_ = 0;
  int flashPageEraseCount_ = 0;
  int flashPageWriteCount_ = 0;
  int lpmCount_ = 0;
  int elpmCount_ = 0;
  int rampzWriteCount_ = 0;
  uint32_t lastSpmAddr_ = 0;
  int eepromWriteCount_ = 0;
  int eepromMissingEempe_ = 0;
  int corruptedResponses_ = 0;
  bool vccEverDriven_ = false;
  bool hostDriveHigh_ = false;
  std::vector<uint8_t> received_;
};
