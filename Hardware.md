# v6502c Hardware Design

This document describes a physical 6502 computer that matches the vMachine
memory map, including the banked-memory design. It is the reference the
emulator follows: where the two differ, the difference is listed in
[Emulator Differences](#emulator-differences).

The design is Apple II-inspired, not Apple II-compatible. It borrows the idea of
numbered expansion slots with a register window and a firmware page per slot,
but uses its own addresses, its own banking scheme, and no video hardware.

## Block Diagram

```
             A0-A15, D0-D7, R/W, PHI2, /RESET, /IRQ, /NMI
  +--------+ ==================================================
  | 65C02  |      |            |             |            |
  +--------+  +--------+  +---------+  +----------+  +-----------+
              | Bank   |  | 128K    |  | 128K     |  | I/O       |
              | logic  |->| SRAM    |  | flash    |  | decode    |
              | slot 0 |->|         |  |          |  | /SLOTn    |
              +--------+  +---------+  +----------+  | /FWn      |
                  |  PA14-PA16, TYPE      ^          +-----------+
                  +-----------------------+             |
                                         +-------+-------+-------+
                                         | Slot1 | Slot2 | Slot3 | ...
                                         | ACIA  | ACIA  | VIA   |
                                         +-------+-------+-------+
```

## Memory Map

| Range         | Contents                                                  |
|---------------|-----------------------------------------------------------|
| `$0000-$7FFF` | Fixed RAM (32K)                                           |
| `$8000-$BFFF` | Window 1: any 16K RAM or ROM bank, set by `$C000`         |
| `$C000-$C0FF` | I/O page: one 16-byte register window per slot            |
| `$C100-$CFFF` | Slot firmware: one 256-byte page per slot (slots 1-F)     |
| `$D000-$FFFF` | Window 2: any 16K RAM or ROM bank, set by `$C001`         |

Window 2 covers `$C000-$FFFF`, but its bottom 4K is never visible: the I/O
decode disables both memory chips in `$C000-$CFFF`. A bank shown in window 2
therefore exposes only its upper 12K, at `$D000-$FFFF`. The same bank shown in
window 1 is visible in full.

At reset, window 1 shows RAM bank 0 and window 2 shows ROM bank 0. That is the
standard configuration MS BASIC runs in.

## Expansion Slots

`$C000-$CFFF` is divided into sixteen slots. Slot *n* owns:

| Window              | Address         | Size      | Select line |
|---------------------|-----------------|-----------|-------------|
| Registers           | `$C0n0-$C0nF`   | 16 bytes  | `/SLOTn`    |
| Firmware (optional) | `$Cn00-$CnFF`   | 256 bytes | `/FWn`      |

Slot 0 has no firmware page, because its page would be the I/O page itself.

| Slot | Registers     | Firmware      | Device                              |
|------|---------------|---------------|-------------------------------------|
| 0    | `$C000-$C00F` | (none)        | Bank control (on the main board)    |
| 1    | `$C010-$C01F` | `$C100-$C1FF` | 6551 ACIA #1, console               |
| 2    | `$C020-$C02F` | `$C200-$C2FF` | 6551 ACIA #2                        |
| 3    | `$C030-$C03F` | `$C300-$C3FF` | 6522 VIA                            |
| 4    | `$C040-$C04F` | `$C400-$C4FF` | File I/O device (emulator only)     |
| 5-F  | `$C050-$C0FF` | `$C500-$CFFF` | Empty                               |

None of the current devices supply firmware. Any address in `$C000-$CFFF` that
no device decodes is reserved; on hardware, reads return whatever is left on the
data bus.

### Slot Decode

```
/CREGION = 74HC138 Y6           ; $C000-$CFFF
           inputs  A=A13  B=A14  C=A15
           enables G1=+5V  /G2A=A12  /G2B=GND

/PAGEn   = 74HC154 #1 Yn        ; page $Cn00-$CnFF
           inputs  A11-A8,  enables /CREGION and GND

/SLOTn   = 74HC154 #2 Yn        ; registers $C0n0-$C0nF
           inputs  A7-A4,   enables /PAGE0 and GND

/FWn     = /PAGEn  (n = 1-F)    ; firmware page for slot n
```

Tying `/G2A` to A12 means Y6 is active only when A15-A12 = `1100`, so
`/CREGION` needs no inverters. `/PAGE0` is the I/O page and feeds the second
'154, so the two decoders together produce all sixteen register selects and
fifteen firmware selects.

None of these selects are qualified by PHI2. The 6551 and 6522 take PHI2
directly, and every other write strobe below is qualified separately.

### Slot Connector Signals

| Signal          | Direction  | Notes                                             |
|-----------------|------------|---------------------------------------------------|
| D0-D7           | Bidir      | Data bus                                          |
| A0-A7           | To card    | Enough for both the register and firmware windows |
| R/W             | To card    |                                                   |
| PHI2            | To card    | System clock                                      |
| `/RESET`        | To card    | From the reset supervisor                         |
| `/IRQ`          | From card  | Open-drain only; pulled up on the main board      |
| `/NMI`          | From card  | Open-drain only; pulled up on the main board      |
| `/SLOTn`        | To card    | Register window `$C0n0-$C0nF`                     |
| `/FWn`          | To card    | Firmware page `$Cn00-$CnFF`                       |
| +5V, GND        |            |                                                   |

A card reads its registers with `/SLOTn` and A0-A3, and its firmware ROM with
`/FWn` and A0-A7. The devices in slots 1-3 may sit on the main board instead of
on cards; they are wired exactly as a card would be.

## Memory Banking

### Physical Layout

The RAM is an AS6C1008 (128K) and the ROM is an SST39SF010A flash (128K). Each
is eight 16K blocks. RAM blocks 6 and 7 hold the fixed 32K, so RAM banks 0-5
are distinct from fixed memory:

| Block | RAM                                     | Flash         |
|-------|-----------------------------------------|---------------|
| 0-5   | RAM banks 0-5                           | ROM banks 0-5 |
| 6     | Fixed `$0000-$3FFF` (bank 6 aliases it) | ROM bank 6    |
| 7     | Fixed `$4000-$7FFF` (bank 7 aliases it) | ROM bank 7    |

Selecting RAM bank 6 or 7 shows fixed RAM a second time; it is harmless but
gains nothing, so the bank count reports 6.

### Slot 0 Registers

| Address       | R/W | Contents                                   | Reset value   |
|---------------|-----|--------------------------------------------|---------------|
| `$C000`       | R/W | Window 1 bank (`$8000-$BFFF`)              | `$00` (RAM 0) |
| `$C001`       | R/W | Window 2 bank (`$C000-$FFFF`)              | `$80` (ROM 0) |
| `$C002`       | R   | Bank counts: ROM high nibble, RAM low      | `$86`         |
| `$C003-$C00F` | —   | Reserved                                   |               |

Both window registers use the same format:

| Bit | Meaning                                                |
|-----|--------------------------------------------------------|
| 7   | 1 = ROM (flash), 0 = RAM                               |
| 6-3 | Reserved; write 0. Stored and read back unchanged      |
| 2-0 | Bank number within the selected chip                   |

The registers are fully readable, so an interrupt handler can save and restore
the current mapping. A new value takes effect on the next bus cycle.

### Bank Register Logic

```
/MEMWE  = NAND(PHI2, NOT R/W)        ; 74HC00
/MEMOE  = NAND(PHI2, R/W)            ; 74HC00

'139 write half:  /G = OR(/MEMWE, /SLOT0)   B,A = A1,A0
                  Y0 -> window 1 '273 CLK
                  Y1 -> window 2 '273 CLK
'139 read half:   /G = OR(/MEMOE, /SLOT0)   B,A = A1,A0
                  Y0 -> window 1 '541 /OE1
                  Y1 -> window 2 '541 /OE1
                  Y2 -> bank count '541 /OE1
```

- Each '273 latches on the rising edge of its clock. The '139 output goes low
  during PHI2 of a write to its register and rises as PHI2 falls, which is when
  the 65C02's write data is valid.
- Both '273s have `/CLR` on `/RESET`.
- Window 2 stores bit 7 inverted: an inverter sits between D7 and its '273 D7
  input, and another between its Q7 output and the readback '541. Software sees
  bit 7 = 1 for ROM, but a cleared register means ROM, so reset selects ROM
  bank 0. Because `/RESET` clears the register before the CPU fetches the reset
  vector, the machine always boots from ROM bank 0.
- The bank count '541 has its inputs strapped to `$86`: D7 and D2-D1 to +5V,
  the rest to GND.

### Address Mapping

Two 74HC153 dual 4-to-1 multiplexers, with select inputs S1 = A15 and S0 = A14,
produce the upper physical address bits and the chip type for every access:

```
A15:A14          00         01         10         11
                 ($0000)    ($4000)    (window 1) (window 2)
PA14             0          1          W1.Q0      W2.Q0
PA15             1          1          W1.Q1      W2.Q1
PA16             1          1          W1.Q2      W2.Q2
TYPE             0          0          W1.Q7      W2.Q7      ; 1 = ROM

/RAM_CE = NAND(NOT TYPE, /CREGION)   ; 74HC00
/ROM_CE = NAND(TYPE, /CREGION)       ; 74HC00
```

- PA14-PA16 go to both memory chips; CPU A0-A13 go to both directly.
- `TYPE` picks which chip is enabled. Both are disabled anywhere in
  `$C000-$CFFF`.
- W2.Q7 here is the *software* value (ROM = 1), taken after the readback
  inverter.
- The '153 enables are tied low.

### Memory Chip Hookup

| Pin         | AS6C1008 (RAM)                  | SST39SF010A (flash)                     |
|-------------|---------------------------------|-----------------------------------------|
| A0-A13      | CPU A0-A13                      | CPU A0-A13                              |
| A14-A16     | PA14-PA16                       | PA14-PA16                               |
| Chip enable | `/CE1` = `/RAM_CE`, `CE2` = +5V | `/CE` = `/ROM_CE`                       |
| `/OE`       | `/MEMOE`                        | `/MEMOE`                                |
| `/WE`       | `/MEMWE`                        | `/MEMWE` through a write-protect jumper |
| D0-D7       | Data bus                        | Data bus                                |

With the jumper removed, a pull-up holds the flash's `/WE` high.

### In-Circuit Flash Programming

The SST39SF010A unlock sequence writes to flash addresses `$5555` and `$2AAA`.
With ROM bank 1 in window 1 (`$C000 = $81`) and ROM bank 0 in window 2
(`$C001 = $80`), those are CPU addresses `$9555` and `$EAAA`, so the whole
sequence runs without switching banks. Writes to the bank registers do not
disturb a sequence in progress, because the flash is not selected during them.

The chip decodes only flash A14-A0 for commands, so any odd bank in window 1
supplies `$5555` and any even bank in window 2 supplies `$2AAA`. Each cell below
is one write, as CPU `address:data` with that mapping:

| Operation    | 1         | 2         | 3         | 4         | 5         | 6         |
|--------------|-----------|-----------|-----------|-----------|-----------|-----------|
| Byte program | 9555:AA   | EAAA:55   | 9555:A0   | addr:data |           |           |
| Sector erase | 9555:AA   | EAAA:55   | 9555:80   | 9555:AA   | EAAA:55   | sector:30 |
| Chip erase   | 9555:AA   | EAAA:55   | 9555:80   | 9555:AA   | EAAA:55   | 9555:10   |
| ID entry     | 9555:AA   | EAAA:55   | 9555:90   |           |           |           |
| ID exit      | any:F0    |           |           |           |           |           |

The final write of a program or erase goes to the target bank: switch window 1
to it after the unlock writes, then write the data or sector command there.
Programming only clears bits, so erase a sector (to `$FF`) before rewriting it.
In ID mode, flash `$0000` reads `$BF` (SST) and `$0001` reads `$B5`. While a
program or erase runs, every flash read returns status: DQ7 is the complement
of the data being programmed (0 for an erase) and DQ6 toggles on each read, so
two reads in a row match once it is done.

The programming code must run from RAM: the flash cannot be read while it is
programming or erasing. The flash's 4K sectors line up with `$D000`, `$E000` and
`$F000` in window 2, and with each 4K of window 1.

### Software Rules

- Switch window 2 only from code in `$0000-$BFFF`, and only with interrupts
  disabled unless the new bank has working IRQ and NMI vectors.
- Every bank that will be mapped into window 2 must supply its own vectors at
  `$FFFA-$FFFF`.
- Vectors in RAM: map a RAM bank into window 1, copy ROM's `$D000-$FFFF` to
  `$9000-$BFFF`, patch it, then map that RAM bank into window 2.
- MS BASIC requires window 1 = RAM 0 and window 2 = ROM 0, and keeps its string
  space at the top of window 1. Code called from BASIC that switches either
  window must restore both before returning.

## Devices

### 6551 ACIA (slots 1 and 2)

The W65C51N is the current part. Both ACIAs are wired the same way:

| Pin             | Connection                                         |
|-----------------|----------------------------------------------------|
| CS0             | +5V                                                |
| `/CS1`          | `/SLOT1` or `/SLOT2`                               |
| RS0, RS1        | A0, A1                                             |
| R/W, PHI2       | CPU                                                |
| `/RES`          | `/RESET`                                           |
| `/IRQ`          | System `/IRQ` (open-drain)                         |
| XTLI            | 1.8432 MHz oscillator, shared by both ACIAs        |
| `/CTS`          | GND (the transmitter is disabled while it is high) |
| `/DCD`, `/DSR`  | GND                                                |
| TxD, RxD        | 5V TTL USB-serial adapter                          |

The ACIA decodes only A0-A1, so its four registers repeat four times through
its 16-byte window.

**Transmit bug:** the W65C51N's status register always reports the transmit
buffer as empty (bit 4 set), even while a byte is still being sent. The
extension ROM polls that bit before each write, so on a W65C51N it will
overrun the transmitter. Either use an older NMOS 6551 (Rockwell R6551 or
Synertek SY6551), which reports the bit correctly, or add a delay of at least
one character time (about 1 ms at 9600 baud) after each write. The emulator's
ACIA reports the bit correctly.

### 6522 VIA (slot 3)

| Pin                        | Connection      |
|----------------------------|-----------------|
| CS1                        | +5V             |
| `/CS2`                     | `/SLOT3`        |
| RS0-RS3                    | A0-A3           |
| R/W, PHI2                  | CPU             |
| `/RES`                     | `/RESET`        |
| `/IRQ`                     | System `/IRQ`   |
| PA0-7, PB0-7, CA1-2, CB1-2 | User I/O header |

Use the W65C22N, which has an open-drain `/IRQ`. The W65C22S drives `/IRQ`
actively in both directions and must not be tied to a shared line without a
diode or gate.

The VIA's timers count PHI2 cycles. The emulator counts instructions instead,
so timer intervals differ.

### File I/O Device (slot 4)

The file I/O device that backs BASIC's `LOAD` and `SAVE` exists only in the
emulator. Real hardware could provide the same 16 registers with a
microcontroller and an SD card, but no such design exists yet. Slot 4 is empty
on a board without one.

## CPU, Clock and Reset

| Item           | Part / connection                                             |
|----------------|---------------------------------------------------------------|
| CPU            | W65C02S                                                       |
| Clock          | 1 MHz oscillator to PHI2 (the emulator runs at roughly 1 MHz) |
| Reset          | DS1813-5 supervisor plus a push button, driving `/RESET`      |
| `/IRQ`, `/NMI` | 3.3K pull-ups; all sources open-drain                         |
| RDY, `/SO`, BE | Pulled up or tied to +5V                                      |


`/RESET` goes to the CPU, both ACIAs, the VIA, both bank '273s, and every slot.

## Parts List

| Part                  | Qty | Type                                 | Job                                           |
|-----------------------|-----|--------------------------------------|-----------------------------------------------|
| W65C02S               | 1   | CPU                                  |                                               |
| AS6C1008-55PCN        | 1   | 128K SRAM                            | Main memory                                   |
| SST39SF010A-70-4C-PHE | 1   | 128K flash                           | ROM                                           |
| W65C51N (or R6551)    | 2   | ACIA                                 | Slots 1 and 2                                 |
| W65C22N               | 1   | VIA                                  | Slot 3                                        |
| 74HC138               | 1   | 3-to-8 line decoder                  | `/CREGION`                                    |
| 74HC154               | 2   | 4-to-16 line decoder                 | `/PAGEn` and `/SLOTn`                         |
| 74HC00                | 1   | Quad 2-input NAND gate               | `/MEMWE`, `/MEMOE`, `/RAM_CE`, `/ROM_CE`      |
| 74HC32                | 1   | Quad 2-input OR gate                 | Slot 0 write and read enables (2 spare)       |
| 74HC04                | 1   | Hex inverter                         | `NOT R/W`, `NOT TYPE`, window 2 bit 7 (×2)    |
| 74HC139               | 1   | Dual 2-to-4 line decoder             | Slot 0 register selects                       |
| 74HC273               | 2   | Octal D flip-flop with clear         | Window 1 and window 2 registers               |
| 74HC541               | 3   | Octal buffer, 3-state                | Register readback and bank counts             |
| 74HC153               | 2   | Dual 4-to-1 data selector            | PA14-PA16 and `TYPE`                          |
| DS1813-5              | 1   | Reset supervisor                     | Power-on and push-button reset                |
| Oscillators           | 2   | 1 MHz and 1.8432 MHz                 | CPU clock and ACIA baud clock                 |

## Emulator Differences

| Area             | Hardware                                       | Emulator                                                  |
|------------------|------------------------------------------------|-----------------------------------------------------------|
| Unmapped `$Cxxx` | Floating data bus                              | Reads `$FF`, writes ignored                               |
| Flash writes     | Ignored unless preceded by the unlock sequence | Program, erase and ID commands; busy time in instructions |
| Flash `/WE`      | Jumper can disable writes                      | Always write-enabled                                      |
| VIA timers       | Count PHI2 cycles                              | Count instructions                                        |
| ACIA status      | W65C51N transmit bug                           | Correct status                                            |
| File I/O device  | Not built                                      | Slot 4                                                    |