# Third-party notices and attribution

This repository is an independent maintained fork of **ATmegaProg** with
additional host tests, hardened STK500v2 protocol handling, pluggable
frontends (stock Mega 2560 shield and bare Mega 2560 direct-wired
all-protocol frontend with HVPP/ISP/HVSP/TPI/PDI headers), and TPI /
PDI-XMEGA support. The fork is distributed under the same GPL-3.0 license as
upstream; the full license text is in [`LICENSE`](LICENSE).

## ATmegaProg (upstream)

- Project: https://github.com/rocob/ATmegaProg
- Upstream version: v1.1.0 / Rev2, commit `83a6e708d27e2e2fac41cca78430c7c0d22ea15e`
- License: GNU General Public License v3.0 (GPL-3.0), see `LICENSE` (unchanged)
- Copyright: original ATmegaProg authors/contributors (rocob and
  contributors)

The firmware architecture, STK500v2 ISP/HVPP/HVSP base, package/device tables
and AVR/STK500 concepts are derived from this upstream fork. See `LICENSE` for
the full GPL-3.0 terms.

## ScratchMonkey

- Project: ScratchMonkey 2.0 (STK500v2/STK600ish compatible programming sketch
  for Arduino), https://github.com/microtherion/ScratchMonkey
- Files consulted as protocol/behavior references:
  `ScratchMonkey.ino`, `SMoGeneral.cpp`, `SMoCommand.cpp`, `SMoHVPP.cpp`,
  `SMoHVSP.cpp`, `SMoTPI.cpp`, `SMoHWIF_HVPP.h`, `SMoHWIF_HVSP.h`,
  `SMoHWIF_TPI.h`, `stk_proto.h`.
- Copyright (c) 2013-2016 Matthias Neeracher <microtherion@gmail.com>
- License: BSD 2-Clause

Logic/behavior adapted (independent HAL implementations, not a wholesale
copy): TPI protocol behavior (entry/erase/read/write sequences, key and NVM
command semantics, guard/idle handling), HVPP control-stack approach and the
default control-stack byte patterns, ISP bit-bang/limp-mode behavior,
HVSP/ISP/STK600 command parity and validation/aliasing (including STK600
HVSP enter/leave aliases `0x3D`/`0x3E`), and STK500v2 protocol constants and
status behavior.

```
BSD 2-Clause License

Copyright (c) 2013-2016, Matthias Neeracher <microtherion@gmail.com>
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice,
   this list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.
```

## LUFA AVRISP-MKII XPROG reference

- Project: LUFA Library, AVRISP-MKII clone XPROG implementation,
  https://github.com/abcminiuser/lufa
- Files consulted as protocol/behavior references:
  `Projects/AVRISP-MKII/Lib/XPROG/XPROGTarget.c/.h`,
  `XPROGProtocol.c/.h`, `TINYNVM.c/.h`, `XMEGANVM.c/.h`.
- Copyright 2021 Dean Camera (dean [at] fourwalledcubicle [dot] com),
  www.lufa-lib.org
- License: MIT

Protocol facts/sequences adapted into independent implementations: TPI
physical/NVM command ordering and TPI guard/identity/NVMEN behavior, shared
XPROG wrapper framing and `SET_PARAM` semantics, `READ_MEM`/`WRITE_MEM`/`ERASE`
mapping, PDI physical enable/disable sequencing, PDI instruction/guard/KEY
behavior, XMEGA NVM register/command sequences, EEPROM page erase sequence,
CRC byte-read sequence and response byte order (`crc >> 16`, then low 16-bit
little-endian), and the default `NVMBASE 0x010001C0` / `EEPPAGESIZE 32`
parameters.

```
MIT License

Copyright (c) 2021 Dean Camera (dean [at] fourwalledcubicle [dot] com)

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

Source comments in `src/targets/tpi.*`, `src/targets/pdi.*`,
`src/targets/xmega_nvm.*` and `src/protocol/cmd_xprog.cpp` record the LUFA
MIT / ScratchMonkey reference for the relevant protocol facts.

## avrdude

- Project: avrdude, https://github.com/avrdudes/avrdude
- License: GPL-2.0 (reference only; not bundled or linked here)
- Usage: protocol payload and host-behavior reference only (STK500v2 XPROG
  client payload shapes, HVPP/ISP/HVSP command expectations and preflight
  usage). No avrdude source code is copied into this repository.

## Other references

- Microchip AVR068 / AVR079 STK500v2 and STK600 documentation, ATmega64A /
  ATtiny datasheets, and the XMEGA PDI documentation were consulted for
  protocol and pin/timing facts.
- Host test-only Python helper `test/py/stk500v2.py` and
  `test/py/golden_vectors.json` originate from the fork's own
  `analysis/test-assets` harness (written for this project).
- U8g2 is an Arduino library dependency of the shield build (installed via
  PlatformIO `lib_deps`, not vendored in this repository).
