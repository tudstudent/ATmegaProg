/*
  Equivalent to the original static initialisers:
    seqNum/msgLength/msgCPoint/msgBuffer/msgState/msgChecksum/msgLastByteMs = 0
    STKP_* = 0, STKP_address = 0
    PARAM_VTARGET_VAL = 50, PARAM_VADJUST_VAL = 50, PARAM_OSC_PSCALE_VAL = 1,
    PARAM_OSC_CMATCH_VAL = 80, PARAM_SCK_DURATION_VAL = 4,
    PARAM_RESET_POLARITY_VAL = 1, PARAM_CONTROLLER_INIT_VAL = 0,
    PARAM_DISCHARGEDELAY_VAL = 0, statusLedMask = 0,
    sckDurationStk600 = false, PARAM_AREF0_VAL = 500, PARAM_AREF1_VAL = 500,
    PARAM_CLOCK_CONF_VAL = 0, rcIdTableRev = 1, ecIdTableRev = 1,
    paramResetLevel = 1,
    controlStack = {0}, controlStackLoaded = false,
    deviceParamsLoaded = false and all device* fields = 0, xprogMode = 0,
    xprogNvmBase = 0x010001C0, xprogEepPageSize = 32,
    xprogNvmCmdReg = 0x33, xprogNvmCsrReg = 0x32, xprogFlashPageSize = 64,
    ZIF40_PIN_* = 0, targetISP = false (ZIF40), ispLimpStep = 0, STKError = 0,
    progMode = STK_PROGMODE_NONE, signature = {0,0,0}, newClear = true,
    STKdump = false, viewMode = 0, currentMCU = {0}, currentMCUpackage = 0,
    HVPP = {0}, HVSP = {0}
*/

#include <string.h>
#include "../V2commands.h"
#include "session.h"

/*
  Equivalent to the original static initialisers:
    seqNum/msgLength/msgCPoint/msgBuffer/msgState/msgChecksum/msgLastByteMs = 0
    STKP_* = 0, STKP_address = 0
    PARAM_VTARGET_VAL = 50, PARAM_VADJUST_VAL = 50, PARAM_OSC_PSCALE_VAL = 1,
    PARAM_OSC_CMATCH_VAL = 80, PARAM_SCK_DURATION_VAL = 4,
    PARAM_RESET_POLARITY_VAL = 1, PARAM_CONTROLLER_INIT_VAL = 0,
    PARAM_DISCHARGEDELAY_VAL = 0, statusLedMask = 0,
    sckDurationStk600 = false, PARAM_AREF0_VAL = 500, PARAM_AREF1_VAL = 500,
    PARAM_CLOCK_CONF_VAL = 0, rcIdTableRev = 1, ecIdTableRev = 1,
    paramResetLevel = 1,
    controlStack = {0}, controlStackLoaded = false,
    deviceParamsLoaded = false and all device* fields = 0, xprogMode = 0,
    xprogNvmBase = 0x010001C0, xprogEepPageSize = 32,
    xprogNvmCmdReg = 0x33, xprogNvmCsrReg = 0x32, xprogFlashPageSize = 64,
    xprogPdiUsart = false, xprogPdiBitUs = 1, xprogPdiUsartBaudKhz = 2000,
    xprogUpdiBitUs = 10, xprogTpiDelayUs = 1,
    xprogTpiUsart = false, xprogTpiUsartBaudKhz = 1000,
    xprogUpdiAppBase = 0, xprogUpdiAppSize = 0,
    xprogUpdiBootBase = 0, xprogUpdiBootSize = 0,
    xprogUpdiFlashBase = 0, xprogUpdiFlashSize = 0,
    xprogUpdiHvPulseUs = 500,
    dwSpmDelayMs = 5, dwEepromDelayMs = 5,
    xprogJtagVariant = 2, jtagActiveVariant = 0, xprogJtagPageSize = 256,
    jtagIdcode = 0,
    ZIF40_PIN_* = 0, targetISP = false (ZIF40), ispLimpStep = 0, STKError = 0,
    progMode = STK_PROGMODE_NONE, signature = {0,0,0}, newClear = true,
    STKdump = false, viewMode = 0, currentMCU = {0}, currentMCUpackage = 0,
    HVPP = {0}, HVSP = {0}
*/
void sessionInitDefaults(Session& s) {
  memset(&s, 0, sizeof(s));
  s.PARAM_VTARGET_VAL = 50;
  s.PARAM_VADJUST_VAL = 50;
  s.PARAM_OSC_PSCALE_VAL = 1;
  s.PARAM_OSC_CMATCH_VAL = 80;
  s.PARAM_SCK_DURATION_VAL = 4;
  s.sckDurationStk600 = false;
  s.PARAM_AREF0_VAL = 500;
  s.PARAM_AREF1_VAL = 500;
  s.PARAM_CLOCK_CONF_VAL = 0;
  s.rcIdTableRev = 1;
  s.ecIdTableRev = 1;
  s.paramResetLevel = 1;
  s.PARAM_RESET_POLARITY_VAL = 1;
  s.PARAM_CONTROLLER_INIT_VAL = 0;
  s.targetISP = false;   // ZIF40
  s.newClear = true;
  s.xprogNvmBase = 0x010001C0;
  s.xprogEepPageSize = 32;
  s.xprogNvmCmdReg = 0x33;
  s.xprogNvmCsrReg = 0x32;
  s.xprogFlashPageSize = 64;
  s.xprogUpdiNvmBase = 0x1000;
  s.xprogUpdiNvmVer = 0xFF;
  s.xprogUpdiFlags = 0;
  s.xprogUpdiAppBase = 0;
  s.xprogUpdiAppSize = 0;
  s.xprogUpdiBootBase = 0;
  s.xprogUpdiBootSize = 0;
  s.xprogUpdiFlashBase = 0;
  s.xprogUpdiFlashSize = 0;
  s.xprogUpdiHvPulseUs = 500;
  s.xprogPdiUsart = false;
  s.xprogPdiBitUs = 1;
  s.xprogPdiUsartBaudKhz = 2000;
  s.xprogUpdiBitUs = 10;
  s.xprogTpiDelayUs = 1;
  s.xprogTpiUsart = false;
  s.xprogTpiUsartBaudKhz = 1000;
  s.xprogJtagVariant = XPRG_JTAG_VARIANT_XMEGA;
  s.jtagActiveVariant = 0;
  s.xprogJtagPageSize = 256;
  s.xprogJtagPageMode = XPRG_JTAG_PAGE_MODE_VIRTUAL;
  s.xprogJtagChainLen = 1;
  s.xprogJtagChainPos = 0;
  s.xprogJtagHalfUs = 2;
  s.jtagIdcode = 0;
  s.xprogParamOverrides = 0;
  s.xprogDevKind = 0;
  s.xprogDevIndex = 0xFFFF;
  s.dwDwdrAltAddr = 0;
  // Classic AVR JTAG boundary-scan defaults: 4-bit IR with the public AVR
  // opcodes (EXTEST=0, IDCODE=1, SAMPLE/PRELOAD=2, BYPASS=0xF, AVR_RESET=0xC;
  // USERCODE is not defined by ATmega128/16 datasheets and must be supplied
  // by the host when a part's BSDL defines it).  Bit 4 (USERCODE) starts
  // unset in jtagBsOpcodeValid.
  s.jtagBsIrBits = 4;
  s.jtagBsPart = 0;
  s.jtagBsOpcode[0] = 0x0;  // EXTEST
  s.jtagBsOpcode[1] = 0x1;  // IDCODE
  s.jtagBsOpcode[2] = 0x2;  // SAMPLE/PRELOAD
  s.jtagBsOpcode[3] = 0xF;  // BYPASS
  s.jtagBsOpcode[4] = 0x0;  // USERCODE (not valid until host supplies)
  s.jtagBsOpcode[5] = 0xC;  // AVR_RESET
  s.jtagBsOpcodeValid = 0x2F;
  s.jtagOcdSregAddr = 0x3F;
  s.jtagOcdSplAddr = 0x3D;
  s.jtagOcdSphAddr = 0x3E;
  s.jtagOcdSpmcsrData = 0;
  s.jtagOcdSpmDelayMs = 5;
  s.jtagOcdEepDelayMs = 5;
  s.jtagOcdEepPageSize = 1;
  s.jtagOcdEepTimeoutMs = 20;
  s.dwRampzAddr = 0;  // 64 KiB-only default; >64 KiB requires RAMPZ configured
  s.dwSpmDelayMs = 5;
  s.dwEepromDelayMs = 5;
  s.dwEepPageSize = 1;
  s.dwEepMode = 0;
  s.dwEepReadyTimeoutMs = 20;
}
