# ATmegaProg
Turn your Arduino Mega 2560 board into a universal programmer

## Maintained fork (this repository)

This repository is a fork of [rocob/ATmegaProg](https://github.com/rocob/ATmegaProg)
(upstream v1.1.0 / Rev2, commit `83a6e708d27e2e2fac41cca78430c7c0d22ea15e`),
distributed under the same GPL-3.0 license (`LICENSE`, unchanged). Attribution
and third-party notices are in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).

Additions over upstream:

- **Two compile-time frontends** (`src/frontends/`, selected in `src/config.h`
  or `-DATMEGAPROG_FRONTEND=<n>`):
  - `shield` (default): stock Mega 2560 shield with ZIF40, 4053 HV routing,
    IDC06 ISP, OLED/keys/LEDs, XPROG adapter support.
  - `bare_atmega64a`: bare Mega 2560 direct-wired **all-protocols** fixture:
    existing ATmega64A HVPP D22-D40 fixture + reset driver, plus direct ISP
    header (D50-D53 hardware SPI), XPROG/TPI + PDI/XMEGA header (D41-D43),
    and HVSP header (D44-D49/A8, profiles 12/13) with external target VCC
    from GPP CH2. See [`FRONTENDS.md`](FRONTENDS.md),
    [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md)
    and the standalone
    [`bare fixture RESET driver schematic`](docs/hardware/bare_reset_driver.md).
- **Portable HAL + host test harness**: the core compiles on the host against
  a fake HAL, with C++ unit tests, bit-level fake TPI/PDI/HVSP targets, a
  firmware simulator, Python STK500v2 integration tests, golden vectors and a
  firmware size/symbol gate.
- **Hardened STK500v2 parser/commands**: validated lengths and fields before
  any pin activity, bounded polling/timeouts, deterministic error responses
  and resync, compile-time command-family gating.
- **Full protocol set on both frontends**: ISP, HVPP, HVSP (including
  STK600 enter/leave aliases `0x3D`/`0x3E`), and XPROG/TPI + XPROG/PDI/XMEGA.
  The shield routes XPROG through its ZIF adapter
  ([`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md)); the
  bare Mega 2560 exposes direct ISP/XPROG/HVSP headers with logged circuits,
  pin map and level-shift requirements in
  [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md).
  **Supported target families:** classic AVR tiny/mega via ISP/HVSP/HVPP,
  reduced-core tinyAVR (ATtiny4/5/9/10/20/40/102/104) via TPI, and XMEGA via
  PDI/XPROG.
  **Not supported:** UPDI, JTAG, debugWIRE, and the XMEGA PDI hardware-USART
  fast path (PDI is software bit-bang; XMEGA VCC must always be supplied
  externally at 3.3 V and needs level shifting on bare).
- **Bare-only all-protocol validation plan**: spare ATmega64A HVPP,
  ATmega644 ISP, XMEGA128 PDI (+ optional HVSP tiny / TPI tiny) with exact
  wiring, commands, expected identities, stop rules and sign-off in
  [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md).
- **Hardware bring-up tooling**: safe read-only serial smoke
  (`tools/serial_smoke.py`), read-only avrdude preflight
  (`tools/avrdude_preflight.ps1`), and explicit read-only XPROG/PDI smoke
  (`tools/xprog_pdi_smoke.py --allow-pdi-read`; stock avrdude 8.3 cannot use
  XPROG over the STK500_2 serial identity).

**Verification status:** all automated tests are host-side only. No hardware
bring-up or real-chip testing has been performed yet; see
[`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md)
and [`docs/test-plan.md`](docs/test-plan.md).

### Build and test

```powershell
pio run -e shield
pio run -e bare_atmega64a
.\test\run_host_tests.ps1      # host C++/Python/tools tests + size/symbol gate
```

Further documentation: [`FRONTENDS.md`](FRONTENDS.md) (frontends, wiring,
reset sequencing, avrdude usage), [`docs/architecture.md`](docs/architecture.md),
[`docs/test-plan.md`](docs/test-plan.md),
[`docs/fake-target-spec.md`](docs/fake-target-spec.md),
[`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md),
[`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md),
[`test/README.md`](test/README.md).

Optional 14-pin HVSP profile (ATtiny24/44/84) uses build flag
`-DATMEGAPROG_BARE_HVSP_PACKAGE=13`; default is profile 12 (8-pin
ATtiny25/45/85).

## Upstream ATmegaProg README

The idea of ​​this project was to create the most universal and, above all, simple programmer for AVR microprocessors. To support as many processors as possible, my requirement was a ZIF40 socket and programming using a high voltage of 12V. I chose high voltage support so that it would be possible to save microprocessors that were disabled by incorrect fuse settings, or if you previously needed another pin by melting the RSTDISBL fuse and you need to reload a new program. This required programming software that supports the ISP (In-System Programming), HVPP (High Voltage Parallel Programming) and HVSP (High Voltage Serial Programming) protocols. My requirement was also PC software support (Avrdude, Atmel Studio). For this compatibility, I chose the STK500 version 2 communication protocol, which is described in the AVR068 document on the Microchip website, and is supported by all of the aforementioned programs. The STK500 protocol communicates with a PC via a serial interface, which greatly simplifies the resulting programmer. You can use an Arduino board that has a built-in USB -> Serial converter for programming and monitoring. I chose the Arduino Mega 2560 board for a sufficient number of pins. The resulting programmer board contains only 4 IOs, a few diodes, resistors and capacitors. A somewhat experienced electronics technician can solder the board himself (SMT soldering is required). The entire programmer is then simply inserted into the Arduino Mega 2560 board, and after uploading the firmware to the mega2560, it can be used immediately. The versatility of the programmer board also predetermines it for the implementation of other protocols such as TPI, PDI and UPDI. In this fork TPI and PDI/XMEGA are implemented on both frontends (shield via the ZIF XPROG adapter; bare via direct D41/D42/D43 pins with external VCC and level shifting for XMEGA); UPDI is not supported.

## Main features:
- support for Avrdude, Atmel Studio and others that support the STK500v2 protocol.
- support for ISP, HVPP and HVSP protocols (HVSP hardening includes STK600 enter/leave aliases 0x3D/0x3E; both shield and bare direct-wire frontends implement all of them; bare HVSP uses external VCC and profile 12/13 direct headers).
- XPROG/TPI programming for reduced-core tinyAVRs (ATtiny4/5/9/10/20/40/102/104) and XPROG/PDI programming for XMEGA devices: on the shield via the XPROG adapter wiring in [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md), and on the bare Mega 2560 via the direct D41/D42/D43 header and level-safe adapter in [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md).
- bare Mega 2560 direct-wired validation of all protocol engines (ATmega64A HVPP, ATmega644 ISP, XMEGA128 PDI, optional HVSP/TPI tinies); see [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md).
- ZIF40 socket for various package sizes from 8 pin to 40 pin.
- using the built-in 6 pin ISP connector, it is possible to program MCUs in larger packages.
- the built-in HV 12V power supply can be programmatically applied to one of the five pins of the ZIF socket (1, 4, 9, 10 and 31).
- connection of a small display to display the programmer status.
- autodetection of the package size.

## High voltage switch example:
<img src="https://github.com/rocob/ATmegaProg/blob/main/images/4053_Example.webp" width="350">
A CMOS 4053 switch is used to switch the pin between the mega2560 MCU and the High Voltage 12V. By default, the pin is connected to the mega2560, which is ensured by a logic level of 1 using a resistor R. After applying Log. 0 to the SEL input, the TARGET pin is switched to HV +12V. This is how pins 1, 4, 9, 10 and 31 of the ZIF socket are connected.

## Currently supported microprocessors:
```
ATmega168/A     tested ISP, HVPP
ATmega168P      tested ISP, HVPP
ATmega168PB
ATmega328       tested ISP, HVPP
ATmega328P      tested ISP, HVPP
ATmega328PB
ATmega48/A      tested ISP, HVPP
ATmega48P       tested ISP, HVPP
ATmega48PB
ATmega8/L/A     tested ISP, HVPP
ATmega88/A      tested ISP, HVPP
ATmega88P       tested ISP, HVPP
ATmega88PB

ATtiny11/L      only HVSP, not yet tested
ATtiny12/L/V
ATtiny13/A
ATtiny15/L
ATtiny22/L
ATtiny2313/A    tested ISP, HVPP
ATtiny24/A/V    tested ISP, HVPP
ATtiny25/V"     tested ISP, HVSP
ATtiny26/L      tested ISP, HVPP
ATtiny261/A
ATtiny28L/V     only HVPP, not yet tested
ATtiny4313      tested ISP, HVPP
ATtiny44/A/V    tested ISP, HVPP
ATtiny45/V      tested ISP, HVPP
ATtiny461/A
ATtiny48
ATtiny84/A/V    tested ISP, HVSP
ATtiny85/V      tested ISP, HVPP
ATtiny88
ATtiny861/A

// big mega, not yet tested
ATmega16/A
ATmega32/A
ATmega8535/L
ATmega164P/PA
ATmega164A
ATmega324P
ATmega324A
ATmega324PA
ATmega324PB
ATmega644P/PA
ATmega644A
ATmega1284P
ATmega1284
ATmega162/V
ATmega8515/L



// other tiny, not yet tested
ATtiny43U         // SO20
ATtiny87          // SO20
ATtiny167         // SO20
ATtiny441         // SO14
ATtiny841         // SO14
ATtiny828         // TQFP32
ATtiny1634        // SO20

// ATtiny 4 / 5 / 9 / 10 / 20 / 40 / 102 / 104 (TPI via shield XPROG adapter)
ATtiny4          // SOT23-6
ATtiny5
ATtiny9
ATtiny10
ATtiny102        // SO8
ATtiny104        // SO14
ATtiny20         // SO14, TSSOP14
ATtiny40         // SO20, TSSOP20

```
## Bugs

Users are encouraged to post their bug reports using git issues or opening an issue in git:

https://github.com/rocob/ATmegaProg/issues

All problem reports must be accompanied by a proper problem definition.
This should include how the problem occurred, the command line and
output from the programmer showing the startup messages and any errors.
A history is also useful, ie did it work before.

## Donations

ATmegaProg has no fees of any kind but donations are accepted.

BTC: 16JvqnECPTZM9kr7VhNH2iUmBxb7WmnUsR

Happy programming!
