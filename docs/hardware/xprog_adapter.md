# XPROG adapter wiring (TPI now, PDI next branch)

The shield frontend exposes the STK500v2 XPROG family (`CMD_XPROG_SETMODE`
0x51, `CMD_XPROG` 0x50) through a small **XPROG adapter** wired to fixed
logical ZIF40 positions. The TPI engine is implemented in this branch; the
PDI/XMEGA engine is the following branch. Shared constants live in
`src/frontends/frontend_shield.h` (`XPROG_PIN_*`) and capabilities in
`FrontendCaps` (`hasTpi`, `hasPdi`: true on shield, false on bare).

## Pin mapping

| Logical ZIF pin | Mega port/bit | Signal | TPI | PDI (next branch) |
|---:|---|---|---|---|
| 1 | PF1 | target VCC | driven HIGH (shield 5 V) | **not driven** by shield; external 3.3 V required |
| 2 | PF2 | XPROG_CLK | TPICLK (output) | PDI_CLK (wired to XMEGA RESET/PDI_CLK) |
| 3 | PF3 | XPROG_DATA | TPIDATA, half-duplex with pull-up for reads | PDI_DATA (bidirectional) |
| 4 | PF4 | target RESET | driven by TPI entry/leave | unused |
| 40 | PB0 | GND | driven LOW | driven LOW |

The mapping is shared by TPI now and PDI later. The TPI engine uses these
fixed `XPROG_PIN_*` logical pins regardless of `currentMCUpackage`; package
table entries are for UI/signature identification:

* profiles 8/9: ATtiny102/104 (existing logical adapter pins);
* profile 11: ATtiny4/5/9/10/20/40 (`size=40`, GND1=40, VCC1=1, RESET=4,
  DATA/MISO=3, CLK/SCK=2, MOSI/XTAL=0); bare fixture profile 10 is unchanged.

## Power and level caveats

* **TPI tinyAVRs:** supply range 1.8-5.5 V, so driving pin 1 HIGH at 5 V from
  the shield is acceptable. The adapter GND (pin 40) and target GND must be
  common.
* **PDI XMEGA (next branch):** XMEGA VCC is a 3.3 V class supply (3.6 V max).
  The PDI engine must never drive logical pin 1 / +5 V. Power the XMEGA from
  an external 3.3 V supply and only connect pin 1 as VCC sense/reference if
  needed. Mega 2560 outputs are 5 V logic: use series resistors and/or level
  shifting on CLK/DATA as required for the XMEGA PDI inputs.
* Do not insert or remove a target while the adapter VCC pin is driven HIGH.
* `LEAVE_PROGMODE` (TPI) sets RESET high and releases DATA/CLK to inputs, but
  leaves VCC and GND as set (ScratchMonkey `Stop` parity). VCC is only
  cycled again by the next `ENTER_PROGMODE`.

## TPI physical layer and timing

* 12-bit frames: start bit LOW, 8 data bits LSB-first, even parity, two stop
  bits HIGH. DATA is half-duplex: output while sending, input with pull-up
  while reading.
* Bit-banged on GPIO with 1 us HAL phase delays (data setup, clock high,
  clock low). This gives roughly 3 us per transmitted bit (~333 kbit/s
  nominal) and 2 us per sampled bit — slow but functional, and well within
  the TPI clock limits. It is a software bit-bang, so timing jitter scales
  with interrupt load; no hardware-USART fast path is implemented yet.
* Entry sequence: drive GND low, VCC low, wait 150 ms, drive RESET/DATA/CLK
  low, RESET high, VCC high, wait 150 ms, RESET low, wait 10 ms, clock 32
  HIGH bits on DATA, write `TPIPCR(0x02) <- 0x07`, read `TPIIR(0x0F)` and
  require `0x80`, send `SKEY 0xE0` + key `FF 88 D8 CD 45 AB 89 12`, then
  poll `TPISR(0x00)` bit 1 (`NVMEN`). Any failure drives RESET high and
  releases DATA/CLK.
* Bounds: `NVMEN` poll 100 `TPISR` reads, `NVMCSR` busy poll (bit 7) 200
  reads, response start-bit scan 256 clock slots. Exhausted polls and missing
  responses return `XPRG_ERR_TIMEOUT`; parity/stop-bit framing errors and a
  bad identity return `XPRG_ERR_FAILED`.
* Limits: `READ_MEM` and `WRITE_MEM` accept at most 256 bytes; `WRITE_MEM`
  requires an even length. TPI has no CRC command (`XPRG_CMD_CRC` returns
  `XPRG_ERR_FAILED`). NVMCMD/NVMCSR I/O addresses default to 0x33/0x32 and
  can be changed with `XPRG_CMD_SET_PARAM` (`NVMCMD_ADDR`/`NVMCSR_ADDR`).

## Frontend scope

* **Shield** (`shield` env): `hasTpi = true`, `hasPdi = true`; XPROG
  commands are handled (`PDI` mode is accepted by SETMODE, but PDI
  subcommands return `XPRG_ERR_FAILED` until the next branch).
* **Bare Mega 2560 fixture** (`bare_atmega64a` env): no adapter pins; XPROG
  and TPI code is compiled out and `0x50`/`0x51` are rejected with
  `STATUS_CMD_FAILED` + `STKError` and no hardware activity (HVPP-only).

## References

Protocol facts cross-checked against ScratchMonkey (`SMoTPI.cpp`,
`SMoHWIF_TPI.h`, BSD-2-Clause) and LUFA AVRISP-MKII (`TINYNVM.c/.h`,
`XPROGProtocol.c`, MIT, Dean Camera). Attribution/license notices for adapted
material are added in the documentation/attribution branch.
