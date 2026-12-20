/*
  commands.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  STK500v2 command dispatcher. Decodes the command byte, emits the STKdump
  trace hook, and calls the per-family handler declared in
  commands_internal.h. Unknown commands take the original default path
  (STKError = cmd, msgLength = 2, STATUS_CMD_UNKNOWN, "FAILED" trace).
*/

#include "../V2commands.h"
#include "../hal/ui.h"
#include "../programmer/session.h"
#include "commands.h"
#include "commands_internal.h"
#include "respond.h"

bool stk500v2Commands(Session& s) {
  uint8_t cmd = s.msgBuffer[0];
  uiTraceCommand(s, cmd);

  switch (cmd) {
    // General commands
    case CMD_SIGN_ON:                 handleSignOn(s); return true;
    case CMD_SET_PARAMETER:           handleSetParameter(s); return true;
    case CMD_GET_PARAMETER:           handleGetParameter(s); return true;
    case CMD_SET_DEVICE_PARAMETERS:   handleSetDeviceParameters(s); return true;
    case CMD_OSCCAL:                  handleOsccal(s); return true;
    case CMD_LOAD_ADDRESS:            handleLoadAddress(s); return true;
    case CMD_FIRMWARE_UPGRADE:        handleFirmwareUpgrade(s); return true;
    case CMD_SET_CONTROL_STACK:       handleSetControlStack(s); return true;

    // XPROG commands (0x50/0x51): shield frontend only; the bare HVPP-only
    // build rejects them cleanly without linking any XPROG/TPI code.
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
    case CMD_XPROG:                   handleXprog(s); return true;
    case CMD_XPROG_SETMODE:           handleXprogSetMode(s); return true;
#else
    case CMD_XPROG:
    case CMD_XPROG_SETMODE:
      respondFailed(s);
      return true;
#endif

    // ISP commands 0x10-0x1D. Implemented only on the shield frontend; the
    // bare HVPP-only build rejects all of them cleanly without linking ISP or
    // bit-banged SPI code.
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
    case CMD_ENTER_PROGMODE_ISP:      handleEnterProgmodeIsp(s); return true;
    case CMD_LEAVE_PROGMODE_ISP:      handleLeaveProgmodeIsp(s); return true;
    case CMD_CHIP_ERASE_ISP:          handleChipEraseIsp(s); return true;
    case CMD_PROGRAM_FLASH_ISP:       handleProgramFlashIsp(s); return true;
    case CMD_READ_FLASH_ISP:          handleReadFlashIsp(s); return true;
    case CMD_PROGRAM_EEPROM_ISP:      handleProgramEepromIsp(s); return true;
    case CMD_READ_EEPROM_ISP:         handleReadEepromIsp(s); return true;
    case CMD_PROGRAM_FUSE_ISP:        handleProgramFuseIsp(s); return true;
    case CMD_READ_FUSE_ISP:           handleReadFuseIsp(s); return true;
    case CMD_PROGRAM_LOCK_ISP:        handleProgramLockIsp(s); return true;
    case CMD_READ_LOCK_ISP:           handleReadLockIsp(s); return true;
    case CMD_READ_SIGNATURE_ISP:      handleReadSignatureIsp(s); return true;
    case CMD_READ_OSCCAL_ISP:         handleReadOsccalIsp(s); return true;
    case CMD_SPI_MULTI:               handleSpiMulti(s); return true;
#else
    case CMD_ENTER_PROGMODE_ISP:
    case CMD_LEAVE_PROGMODE_ISP:
    case CMD_CHIP_ERASE_ISP:
    case CMD_PROGRAM_FLASH_ISP:
    case CMD_READ_FLASH_ISP:
    case CMD_PROGRAM_EEPROM_ISP:
    case CMD_READ_EEPROM_ISP:
    case CMD_PROGRAM_FUSE_ISP:
    case CMD_READ_FUSE_ISP:
    case CMD_PROGRAM_LOCK_ISP:
    case CMD_READ_LOCK_ISP:
    case CMD_READ_SIGNATURE_ISP:
    case CMD_READ_OSCCAL_ISP:
    case CMD_SPI_MULTI:
      respondFailed(s);
      return true;
#endif

    // HVPP commands
    case CMD_ENTER_PROGMODE_PP:       handleEnterProgmodePp(s); return true;
    case CMD_LEAVE_PROGMODE_PP:       handleLeaveProgmodePp(s); return true;
    case CMD_CHIP_ERASE_PP:           handleChipErasePp(s); return true;
    case CMD_PROGRAM_FLASH_PP:        handleProgramFlashPp(s); return true;
    case CMD_READ_FLASH_PP:           handleReadFlashPp(s); return true;
    case CMD_PROGRAM_EEPROM_PP:       handleProgramEepromPp(s); return true;
    case CMD_READ_EEPROM_PP:          handleReadEepromPp(s); return true;
    case CMD_PROGRAM_FUSE_PP:         handleProgramFusePp(s); return true;
    case CMD_READ_FUSE_PP:            handleReadFusePp(s); return true;
    case CMD_PROGRAM_LOCK_PP:         handleProgramLockPp(s); return true;
    case CMD_READ_LOCK_PP:            handleReadLockPp(s); return true;
    case CMD_READ_SIGNATURE_PP:       handleReadSignaturePp(s); return true;
    case CMD_READ_OSCCAL_PP:          handleReadOsccalPp(s); return true;

    // HVSP commands 0x30-0x3C plus STK600 enter/leave aliases 0x3D/0x3E.
    // Shield frontend only; the bare HVPP-only build rejects all of them
    // cleanly without linking HVSP helpers.
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
    case CMD_ENTER_PROGMODE_HVSP:
    case CMD_ENTER_PROGMODE_HVSP_STK600:
      handleEnterProgmodeHvsp(s);
      return true;
    case CMD_LEAVE_PROGMODE_HVSP:
    case CMD_LEAVE_PROGMODE_HVSP_STK600:
      handleLeaveProgmodeHvsp(s);
      return true;
    case CMD_CHIP_ERASE_HVSP:         handleChipEraseHvsp(s); return true;
    case CMD_PROGRAM_FLASH_HVSP:      handleProgramFlashHvsp(s); return true;
    case CMD_READ_FLASH_HVSP:         handleReadFlashHvsp(s); return true;
    case CMD_PROGRAM_EEPROM_HVSP:     handleProgramEepromHvsp(s); return true;
    case CMD_READ_EEPROM_HVSP:        handleReadEepromHvsp(s); return true;
    case CMD_PROGRAM_FUSE_HVSP:       handleProgramFuseHvsp(s); return true;
    case CMD_READ_FUSE_HVSP:          handleReadFuseHvsp(s); return true;
    case CMD_PROGRAM_LOCK_HVSP:       handleProgramLockHvsp(s); return true;
    case CMD_READ_LOCK_HVSP:          handleReadLockHvsp(s); return true;
    case CMD_READ_SIGNATURE_HVSP:     handleReadSignatureHvsp(s); return true;
    case CMD_READ_OSCCAL_HVSP:        handleReadOsccalHvsp(s); return true;
#else
    case CMD_ENTER_PROGMODE_HVSP:
    case CMD_LEAVE_PROGMODE_HVSP:
    case CMD_CHIP_ERASE_HVSP:
    case CMD_PROGRAM_FLASH_HVSP:
    case CMD_READ_FLASH_HVSP:
    case CMD_PROGRAM_EEPROM_HVSP:
    case CMD_READ_EEPROM_HVSP:
    case CMD_PROGRAM_FUSE_HVSP:
    case CMD_READ_FUSE_HVSP:
    case CMD_PROGRAM_LOCK_HVSP:
    case CMD_READ_LOCK_HVSP:
    case CMD_READ_SIGNATURE_HVSP:
    case CMD_READ_OSCCAL_HVSP:
    case CMD_ENTER_PROGMODE_HVSP_STK600:
    case CMD_LEAVE_PROGMODE_HVSP_STK600:
      respondFailed(s);
      return true;
#endif
    default:
      break;
  }

  // Unknown command (original else branch): AVR068 STATUS_CMD_UNKNOWN (0xC9).
  // STKError and the existing "FAILED" UI trace line are kept unchanged.
  uiTraceLine(s, "FAILED");
  s.STKError = s.msgBuffer[0];

  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_UNKNOWN;
  return true;
}
