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
             A0-A15, D0-D7, R/W, CLK, /RESET, /IRQ, /NMI, RDY
  +--------+ ===========================================================
  | 65C02  |      |            |            |             |          |
  +--------+  +--------+  +---------+  +---------+  +-----------+  +---------+
              | Bank   |  | 512K    |  | 512K    |  | I/O       |  | Bus     |
              | logic  |->| SRAM    |  | flash   |  | decode    |->| buffers |
              | regs   |->|         |  |         |  | /SLOT_EN  |  +---------+
              +--------+  +---------+  +---------+  | /SYS_REG  |       |
                  |  PA14-PA18, ROM/RAM  ^          +-----------+       |
                  +----------------------+               expansion connector
  main board                                                            |
  - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - | - -
  backplane          +-------------+                                    |
                     | Slot decode |<===================================+
                     | /SLOTn /FWn |
                     +-------------+
                       |        |
                   +--------+-------+
                   | Slot1  | Slot2 | ...
                   | Serial | VIA + |
                   | 2 ACIA | LPT   |
                   +--------+-------+
```

The main board has no slots of its own. Every slot device, including the ACIAs
and the VIA, is a card on a separate backplane board, which plugs into the main
board's expansion connector.

## Memory Map

| Range         | Contents                                              |
|---------------|-------------------------------------------------------|
| `$0000-$7FFF` | Fixed RAM (32K)                                       |
| `$8000-$BFFF` | Window 1: any 16K RAM or ROM bank, set by `$C000`     |
| `$C000-$C0FF` | I/O page: one 32-byte register window per slot        |
| `$C100-$C1FF` | Reserved                                              |
| `$C200-$CFFF` | Slot firmware: one 512-byte window per slot (1-7)     |
| `$D000-$FFFF` | Window 2: any 16K RAM or ROM bank, set by `$C001`     |

Window 2 covers `$C000-$FFFF`, but its bottom 4K is never visible: the I/O
decode disables both memory chips in `$C000-$CFFF`. A bank shown in window 2
therefore exposes only its upper 12K, at `$D000-$FFFF`. The same bank shown in
window 1 is visible in full.

At reset, window 1 shows RAM bank 0 and window 2 shows ROM bank 0. That is the
standard configuration MS BASIC runs in.

## Expansion Slots

`$C000-$CFFF` holds the system registers and seven slots. Slot *n* owns:

| Window              | Start          | Size      | Select line |
|---------------------|----------------|-----------|-------------|
| Registers           | `$C000 + 32n`  | 32 bytes  | `/SLOTn`    |
| Firmware (optional) | `$C000 + 512n` | 512 bytes | `/FWn`      |

`$C000-$C01F` is not a slot: it is the main board's system register window,
selected by `/SYS_REG`. Only `$C000-$C002` are defined; the rest of the window
is reserved for future registers (see [System Registers](#system-registers)).
The matching firmware window would overlap the I/O page, so its upper half,
`$C100-$C1FF`, is reserved too.

| Slot | Registers     | Firmware      | Device                          |
|------|---------------|---------------|---------------------------------|
| —    | `$C000-$C01F` | (none)        | System registers (main board)   |
| 1    | `$C020-$C03F` | `$C200-$C3FF` | Serial card: two 6551 ACIAs     |
| 2    | `$C040-$C05F` | `$C400-$C5FF` | Parallel port card: 6522 VIA    |
| 3    | `$C060-$C07F` | `$C600-$C7FF` | RTC card (planned)              |
| 4    | `$C080-$C09F` | `$C800-$C9FF` | File I/O device (emulator only) |
| 5    | `$C0A0-$C0BF` | `$CA00-$CBFF` | Empty                           |
| 6    | `$C0C0-$C0DF` | `$CC00-$CDFF` | Empty                           |
| 7    | `$C0E0-$C0FF` | `$CE00-$CFFF` | Empty                           |

Firmware that indexes its registers with X = 32n (`LDA $C000,X`) runs in any
slot, and code running in its firmware window finds its own slot number as
bits 1-3 of the program counter's high byte.

The serial and parallel port cards each have a firmware EEPROM, but no
firmware has been written for either yet; no other device supplies firmware.
Any address in `$C000-$CFFF` that no device decodes is reserved. On hardware, a
read from an empty slot or a reserved slot address returns `$FF` (the backplane
pulls the data bus up). A reserved address in `$C000-$C01F` may float or may
reach a system register on the main board; software must not use it.

A card that needs more than 512 bytes of firmware can page a larger EEPROM
through its window. A 74HC273 in the card's register window, cleared by
`/RESET`, drives EEPROM A9 and up, while A8 comes from the bus. If every bank
repeats the same code in its lower 256 bytes, that half is always visible, so
the code that switches banks never pages itself out. No card does this yet.

### Slot Decode

The decode is split between the two boards. The main board decodes only what it
needs itself: the whole slot region, and its own system registers.

```
Main board:

/SLOT_EN = 74HC138 Y6           ; $C000-$CFFF
           inputs  A=A13  B=A14  C=A15
           enables G1=+5V  /G2A=GND  /G2B=A12

/SYS_REG = 74HC688 /P=Q         ; system registers $C000-$C01F
           P0 = GND,  P1-P7 = A5-A11,  Q0-Q7 = GND,  /G = /SLOT_EN

Backplane (slots 1-7):

/FWn     = 74HC138 #1 Yn        ; firmware window $C000+512n, 512 bytes
           inputs  A=A9  B=A10  C=A11
           enables G1=+5V  /G2A=/SLOT_EN  /G2B=GND

/SLOTn   = 74HC138 #2 Yn        ; slot registers $C000+32n, 32 bytes, n = 1-7
           inputs  A=A5  B=A6  C=A7
           enables G1=+5V  /G2A=/FW0  /G2B=A8
           Y0 not connected
```

`/SLOT_EN` is low for any access to `$C000-$CFFF`, the whole slot region; it is
not a per-slot select like `/SLOTn`. Tying `/G2B` to A12 means Y6 is active only
when A15-A12 = `1100`, so `/SLOT_EN` needs no inverters.

The '688 is an 8-bit comparator. Its `/P=Q` output goes low when it is enabled
and every P input equals its Q input, so with the Q inputs on GND it is low
only when `/SLOT_EN` is low and A11-A5 are all zero: `$C000-$C01F`, the same
32-byte window every slot gets. P0 is tied to GND, so it always matches.

On the backplane, `/FW0` is not a firmware select: it covers `$C000-$C1FF`,
which holds the I/O page, and it enables the second '138. Tying the second
'138's `/G2B` to A8 keeps `$C100-$C1FF` from selecting a register window, so
that page is unused. The second '138's Y0 would select `$C000-$C01F`, which
holds the main board's system registers, so it is left unconnected and no card
can answer there.

The first '138's `/G2B` could equally be tied to A12, which is always low while
`/SLOT_EN` is; GND is simpler to route. Eight 512-byte windows fill
`$C000-$CFFF`, so the system has at most seven slots.

None of these selects are qualified by `CLK`. The 6551 and 6522 take `CLK`
directly on their PHI2 pins, and every other write strobe below is qualified
separately.

### Slot Connector Signals

| Signal   | Direction | Notes                                        |
|----------|-----------|----------------------------------------------|
| D0-D7    | Bidir     | Data bus                                     |
| A0-A15   | To card   | Full address bus                             |
| R/W      | To card   |                                              |
| CLK      | To card   | System clock                                 |
| `/RESET` | To card   | From the 555 reset circuit                   |
| `/IRQ`   | From card | Open-drain only; pulled up on the main board |
| `/NMI`   | From card | Open-drain only; pulled up on the main board |
| RDY      | Bidir     | Open-drain only; pulled up on the main board |
| `/SLOTn` | To card   | Register window, 32 bytes at `$C000 + 32n`   |
| `/FWn`   | To card   | Firmware window, 512 bytes at `$C000 + 512n` |
| +5V, GND |           |                                              |

A card reads its registers with `/SLOTn` and A0-A4, and its firmware ROM with
`/FWn` and A0-A8. A card that needs fewer than 32 registers can leave the top
address lines undecoded, so its registers repeat through the window. The rest of the address bus is there for cards that want to
watch the whole bus, such as a bus monitor or debugger. A card can't put memory
outside its slot windows: there is no `/INHIBIT` line to disable the main
board's RAM and ROM, and no DMA. A card that needs a lot of storage, like a
framebuffer or a block device, sits behind a data port in its register window
instead. A slow card can pull RDY low to add wait states. The CPU
drives RDY low itself while it executes `WAI`, so a card must never drive it
high.

### Expansion Connector

The main board connects to the backplane through one 2x20 0.1" header. It
carries the buffered system bus plus `/SLOT_EN`; the backplane builds the slot
selects itself. Each board has a shrouded, keyed 2x20 box header, and a
standard 40-pin female-to-female IDC ribbon cable (the kind used for Raspberry
Pi GPIO) joins them. Both boards are 160 × 100 mm (Eurocard), with mounting
holes in the same places, and the backplane stacks on standoffs above the main
board. On the backplane the box header is slot 0, at the opposite end of the
board from the main board's header, so the cable runs the length of the stack:
about 20 cm. Keep it no longer than that.

| Pin | Signal        | Pin | Signal        |
|-----|---------------|-----|---------------|
| 1   | +5V           | 2   | +5V           |
| 3   | D0            | 4   | D1            |
| 5   | D2            | 6   | D3            |
| 7   | D4            | 8   | D5            |
| 9   | D6            | 10  | D7            |
| 11  | R/W           | 12  | `/SLOT_EN`    |
| 13  | GND           | 14  | CLK           |
| 15  | GND           | 16  | A0            |
| 17  | A1            | 18  | A2            |
| 19  | A3            | 20  | A4            |
| 21  | A5            | 22  | A6            |
| 23  | A7            | 24  | A8            |
| 25  | A9            | 26  | GND           |
| 27  | Reserved (NC) | 28  | GND           |
| 29  | A10           | 30  | A11           |
| 31  | A12           | 32  | A13           |
| 33  | A14           | 34  | A15           |
| 35  | `/RESET`      | 36  | `/IRQ`        |
| 37  | `/NMI`        | 38  | RDY           |
| 39  | +5V           | 40  | +5V           |

Pins are numbered odd/even, as on an IDC header: odd pins in one row, even pins
in the other, and conductor *n* of a ribbon cable on pin *n*. So CLK (pin 14)
has a ground conductor on each side.

The pinout is safe if the connector is plugged in rotated 180°, which maps pin
*n* to pin 41-*n*. Every power pin lands on a pin of the same kind (+5V on 1, 2,
39 and 40; GND on 13 and 28, 15 and 26), so a reversed cable cannot short +5V
to GND. CLK lands on the unconnected pin 27. The keyed headers and plugs stop a
reversed plug from going in at all; the pinout covers a cable with one plug
crimped backwards.

### Bus Buffers

The CPU does not drive the connector directly; the cable and the cards are
too much load. All buffers sit on the main board, between the CPU's bus and the
connector:

```
A0-A7                -> 74HC541 #3 -> connector      ; /OE1, /OE2 = GND
A8-A15               -> 74HC541 #4 -> connector      ; /OE1, /OE2 = GND
R/W, CLK, /RESET,    -> 74HC541 #5 -> connector      ; /OE1, /OE2 = GND
/SLOT_EN                (4 spare)
D0-D7               <-> 74HC245    <-> connector     ; A side = CPU, /OE = GND

DIR = OR(OR(NOT R/W, /SLOT_EN), NOT /SYS_REG)        ; 74HC32, 74HC04
```

- The '245 is always enabled. `DIR` is high (A to B, CPU to connector) on
  every cycle except a read from a card, so a card watching the bus sees the
  data of every write and of every onboard read too.
- `DIR` is low (B to A, connector to CPU) only when R/W = 1, `/SLOT_EN` is low
  and `/SYS_REG` is high: a read from `$C020-$CFFF`. Leaving `/SYS_REG` out
  would make the '245 fight the system register readback '541s.
- The onboard RAM and flash are disabled throughout `$C000-$CFFF`, so nothing
  else drives the CPU's data bus while the '245 does.
- `/IRQ`, `/NMI` and RDY are open-drain and are not buffered. Their pull-ups are
  on the main board only; the backplane must not add its own.
- A series resistor of about 33Ω at the CLK buffer's output damps ringing on
  the cable.
- Nothing that answers in `$C020-$CFFF` may sit on the CPU side of the
  buffers. A future onboard device goes on the connector side, wired like a
  card.

### Backplane

The backplane is a separate 4-layer board with slot 0 (the expansion connector
from the main board) and slots 1-7. Besides the slot decode above, it has:

- The two '138s, fed from slot 0's A4-A11 and `/SLOT_EN`.
- 10K pull-up resistors on D0-D7, so a read from an empty slot returns `$FF`,
  matching the emulator.
- The slot connectors. Every slot gets the same bus; only `/SLOTn` and `/FWn`
  differ.

All power comes from the main board through slot 0's four +5V pins.

Slots 1-7 use the expansion connector's pinout with two pins changed:

| Pin | Slot 0     | Slots 1-7 |
|-----|------------|-----------|
| 12  | `/SLOT_EN` | `/SLOTn`  |
| 27  | NC         | `/FWn`    |

Each slot is a vertical 2x20 female pin socket. A card has a right-angle
shrouded 2x20 box header along one edge, which plugs into the socket; the
shroud makes the joint stiffer than a bare pin header. A plain right-angle
2x20 pin header also fits. The socket is not keyed, so a card can go in
rotated 180°. Power still lands on power, so nothing shorts, but the card's
data pins land on RDY, `/IRQ`, `/NMI`, `/RESET` and A12-A15 and can fight
them, so the card won't work. Mark pin 1 on the silkscreen of both boards.

Card layout: on a card, pin 1 of the slot connector is 24.5 mm from the card's
back edge, with pins 1-40 running toward the front. The backplane puts pin 1
of each slot socket the same distance from its own back edge, so the backs of
the cards line up with the back of the backplane.

The slots are 21 mm apart, spread across the whole width of the backplane.
Take off the card's own 1.6 mm board and about 2 mm for the trimmed leads on
the back of the next card, and a card's parts can stand about 17 mm tall.
Each card's parts face the next slot up, so slot 1's card hangs 1-2 mm past
the edge of the backplane, and slot 7's card faces the expansion connector.

## Memory Banking

### Physical Layout

The RAM is an AS6C4008 (512K) and the ROM is an SST39SF040 flash (512K). Each
is thirty-two 16K blocks. RAM blocks 30 and 31 hold the fixed 32K, so RAM banks
0-29 are distinct from fixed memory:

| Block | RAM                                      | Flash          |
|-------|------------------------------------------|----------------|
| 0-29  | RAM banks 0-29                           | ROM banks 0-29 |
| 30    | Fixed `$0000-$3FFF` (bank 30 aliases it) | ROM bank 30    |
| 31    | Fixed `$4000-$7FFF` (bank 31 aliases it) | ROM bank 31    |

Selecting RAM bank 30 or 31 shows fixed RAM a second time; it is harmless but
gains nothing. There is no bank count register: software assumes 32 ROM banks
and 30 usable RAM banks.

### System Registers

| Address       | R/W | Contents                      | Reset value   |
|---------------|-----|-------------------------------|---------------|
| `$C000`       | R/W | Window 1 bank (`$8000-$BFFF`) | `$00` (RAM 0) |
| `$C001`       | R/W | Window 2 bank (`$C000-$FFFF`) | `$80` (ROM 0) |
| `$C002`       | W   | POST code (LEDs)              | `$00` (off)   |
| `$C003-$C01F` | —   | Reserved                      |               |

Both window registers use the same format:

| Bit | Meaning                                           |
|-----|---------------------------------------------------|
| 7   | 1 = ROM (flash), 0 = RAM                          |
| 6-5 | Reserved; write 0. Stored and read back unchanged |
| 4-0 | Bank number within the selected chip              |

The registers are fully readable, so an interrupt handler can save and restore
the current mapping. A new value takes effect on the next bus cycle.

Bits 6-5 have no effect on the mapping, so `$FF` selects ROM bank 31. Write
them as 0 anyway, so that a later board can use them without breaking
existing software.

### Bank Register Logic

```
/MEM_WE = NAND(CLK, NOT R/W)         ; 74HC00
/MEM_OE = NAND(CLK, R/W)             ; 74HC00

'139 write half:  /G = OR(/MEM_WE, /SYS_REG) B,A = A1,A0
                  Y0 = /WIN1_WE  -> window 1 '273 CP
                  Y1 = /WIN2_WE  -> window 2 '273 CP
                  Y2 = /POST_WE  -> POST '273 CP
'139 read half:   /G = OR(/MEM_OE, /SYS_REG) B,A = A1,A0
                  Y0 = /WIN1_OE  -> window 1 '541 /OE1
                  Y1 = /WIN2_OE  -> window 2 '541 /OE1
```

- Each '273 latches on the rising edge of its clock input (CP, pin 11), not
  while its strobe is low. `/WIN1_WE` or `/WIN2_WE` goes low while `CLK` is
  high during a write to that register and rises as `CLK` falls, which is when
  the 65C02's write data is valid.
- All three '273s (both windows and the POST register) have `/CLR` on
  `/RESET`.
- Window 2 stores bit 7 inverted: an inverter sits between D7 and its '273 D7
  input, and another between its Q7 output and the readback '541. Software sees
  bit 7 = 1 for ROM, but a cleared register means ROM, so reset selects ROM
  bank 0. Because `/RESET` clears the register before the CPU fetches the reset
  vector, the machine always boots from ROM bank 0.

### Address Mapping

Three 74HC153 dual 4-to-1 multiplexers, with select inputs S1 = A15 and S0 =
A14, produce the upper physical address bits and the chip type for every access:

```
A15:A14          00         01         10         11
                 ($0000)    ($4000)    (window 1) (window 2)
PA14             0          1          W1.Q0      W2.Q0
PA15             1          1          W1.Q1      W2.Q1
PA16             1          1          W1.Q2      W2.Q2
PA17             1          1          W1.Q3      W2.Q3
PA18             1          1          W1.Q4      W2.Q4
ROM/RAM          0          0          W1.Q7      W2.Q7      ; 1 = ROM

/RAM_CE = NAND(RAM/ROM, /SLOT_EN)   ; 74HC00
/ROM_CE = NAND(ROM/RAM, /SLOT_EN)   ; 74HC00
```

- PA14-PA18 go to both memory chips; CPU A0-A13 go to both directly.
- `ROM/RAM` (high = ROM) picks which chip is enabled; `RAM/ROM` is its
  inverse from the 74HC04. Both chips are disabled anywhere in
  `$C000-$CFFF`.
- W2.Q7 here is the *software* value (ROM = 1), taken after the readback
  inverter.
- The '153 enables are tied low.

### Memory Chip Hookup

| Pin         | AS6C4008 (RAM)    | SST39SF040 (flash)                       |
|-------------|-------------------|------------------------------------------|
| A0-A13      | CPU A0-A13        | CPU A0-A13                               |
| A14-A18     | PA14-PA18         | PA14-PA18                                |
| Chip enable | `/CE` = `/RAM_CE` | `/CE` = `/ROM_CE`                        |
| `/OE`       | `/MEM_OE`         | `/MEM_OE`                                |
| `/WE`       | `/MEM_WE`         | `/MEM_WE` through a write-protect jumper |
| D0-D7       | Data bus          | Data bus                                 |

The upper address pins are not in the same order on the two chips:

| Signal | AS6C4008 pin | SST39SF040 pin |
|--------|--------------|----------------|
| PA14   | 3            | 29             |
| PA15   | 31           | 3              |
| PA16   | 2            | 2              |
| PA17   | 30           | 30             |
| PA18   | 1            | 1              |

With the jumper removed, a pull-up holds the flash's `/WE` high.

### In-Circuit Flash Programming

The SST39SF040 unlock sequence writes to flash addresses `$5555` and `$2AAA`.
With ROM bank 1 in window 1 (`$C000 = $81`) and ROM bank 0 in window 2
(`$C001 = $80`), those are CPU addresses `$9555` and `$EAAA`, so the whole
sequence runs without switching banks. Writes to the bank registers do not
disturb a sequence in progress, because the flash is not selected during them.

The chip decodes only flash A14-A0 for commands, so any odd bank in window 1
supplies `$5555` and any even bank in window 2 supplies `$2AAA`. Each cell below
is one write, as CPU `address:data` with that mapping:

| Operation    | 1       | 2       | 3       | 4         | 5       | 6         |
|--------------|---------|---------|---------|-----------|---------|-----------|
| Byte program | 9555:AA | EAAA:55 | 9555:A0 | addr:data |         |           |
| Sector erase | 9555:AA | EAAA:55 | 9555:80 | 9555:AA   | EAAA:55 | sector:30 |
| Chip erase   | 9555:AA | EAAA:55 | 9555:80 | 9555:AA   | EAAA:55 | 9555:10   |
| ID entry     | 9555:AA | EAAA:55 | 9555:90 |           |         |           |
| ID exit      | any:F0  |         |         |           |         |           |

The final write of a program or erase goes to the target bank: switch window 1
to it after the unlock writes, then write the data or sector command there.
Programming only clears bits, so erase a sector (to `$FF`) before rewriting it.
In ID mode, flash `$0000` reads `$BF` (SST) and `$0001` reads `$B7`. While a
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

### Serial Card (slot 1)

The serial card carries two W65C51N ACIAs, each with its own port. A2 picks the
ACIA and A3-A4 are not decoded, so each ACIA's four registers appear four
times. Software uses the first copy:

| ACIA | Registers     | Copies                                      | Use     |
|------|---------------|---------------------------------------------|---------|
| #1   | `$C020-$C023` | `$C028-$C02B`, `$C030-$C033`, `$C038-$C03B` | Console |
| #2   | `$C024-$C027` | `$C02C-$C02F`, `$C034-$C037`, `$C03C-$C03F` | Spare   |

Both ACIAs are wired the same way except for CS0:

| Pin            | Connection                                          |
|----------------|-----------------------------------------------------|
| CS0            | NOT A2 (ACIA #1), A2 (ACIA #2)                      |
| `/CS1`         | `/SLOT1`                                            |
| RS0, RS1       | A0, A1                                              |
| R/W            | CPU                                                 |
| PHI2           | `CLK`                                               |
| `/RES`         | `/RESET`                                            |
| `/IRQ`         | System `/IRQ` (open-drain)                          |
| XTAL1          | 1.8432 MHz oscillator; XTAL2 and RxC not connected  |
| Modem signals  | TxD, RxD, `/RTS`, `/CTS`, `/DTR`, `/DSR`, `/DCD`    |

Each port has two connectors, and either can be used:

- **DE9 plug**, wired as DTE like a PC serial port, through two MAX232s. It
  carries every modem signal above; RI (pin 9) is not connected. Use a
  null-modem cable to reach a PC or USB-serial adapter.
- **9-pin TTL header** for a USB-TTL adapter. Pins 1-6 match an FTDI cable
  (GND, `/RTS`, VCC, RxD, TxD, `/CTS`); pins 7-9 are `/DTR`, `/DSR` and `/DCD`.
  VCC goes through a jumper, so the card and the adapter don't both drive +5V
  unless you choose to.

The MAX232 receiver outputs reach the ACIA through 1K resistors, so a device on
the TTL header overrides them. 4.7K pull-ups from a MAX232's V+ hold the
RS-232 CTS, DSR and DCD inputs asserted when no cable drives them. That matters
for CTS: the ACIA's transmitter stops while `/CTS` is high, and an unplugged
RS-232 input otherwise reads as deasserted. A connected device still controls
all three lines.

The card's firmware window, `$C200-$C3FF`, is a 28C256 (or pin-compatible
28C64B) EEPROM programmed off the board. A0-A8 come from the bus and its other
address lines are tied to GND; `/CE` is `/FW1`, `/OE` is NOT R/W, and `/WE` is
tied high. Both ACIAs share the one window.

**Transmit bug:** the W65C51N's status register always reports the transmit
buffer as empty (bit 4 set), even while a byte is still being sent. The
extension ROM polls that bit before each write, so on a W65C51N it will
overrun the transmitter. Either use an older NMOS 6551 (Rockwell R6551 or
Synertek SY6551), which reports the bit correctly, or add a delay of at least
one character time (about 1 ms at 9600 baud) after each write. The emulator's
ACIA reports the bit correctly.

### Parallel Port Card (slot 2)

The parallel port card carries a W65C22N VIA, a PC-style printer port on a
female DB25, and a firmware EEPROM. The VIA's sixteen registers fill half the
slot's register window, so it needs no decode logic. A4 is not decoded, so the
registers appear at `$C040-$C04F` and again at `$C050-$C05F`; software uses the
first copy:

| Pin      | Connection    |
|----------|---------------|
| CS1      | +5V           |
| `/CS2`   | `/SLOT2`      |
| RS0-RS3  | A0-A3         |
| R/W      | CPU           |
| PHI2     | `CLK`         |
| `/RES`   | `/RESET`      |
| `/IRQ`   | System `/IRQ` |

Use the W65C22N, which has an open-drain `/IRQ`. The W65C22S drives `/IRQ`
actively in both directions and must not be tied to a shared line without a
diode or gate.

#### Printer Port

The DB25 follows the PC's pinout, so a standard PC printer cable plugs into
it. Port A carries the data, because CA1 and CA2 are port A's handshake lines:

| DB25  | Signal      | Dir | VIA     | Pull     | Notes                                    |
|-------|-------------|-----|---------|----------|------------------------------------------|
| 1     | `/STROBE`   | Out | CA2     | Up       | CA2 in manual output mode (see below)    |
| 2-9   | D0-D7       | Out | PA0-PA7 | —        | DDRA can turn them around to read        |
| 10    | `/ACK`      | In  | CA1     | Up       | Falling edge sets IFR bit 1              |
| 11    | BUSY        | In  | PB6     | Up       | `BIT` copies it into the V flag          |
| 12    | PE          | In  | PB5     | Up       | Paper end                                |
| 13    | SELECT      | In  | PB4     | **Down** | Printer online                           |
| 14    | `/AUTOFD`   | Out | PB1     | Up       |                                          |
| 15    | `/ERROR`    | In  | PB3     | Up       |                                          |
| 16    | `/INIT`     | Out | PB0     | Up       |                                          |
| 17    | `/SELECTIN` | Out | PB2     | Up       |                                          |
| 18-25 | GND         |     |         |          |                                          |

- The eight pull-ups are one 4.7K bussed 9-pin SIP; the SELECT pull-down is a
  single 4.7K resistor to GND. Both sit on the VIA side of the series
  resistors.
- Every DB25 signal, and each of the three VIA pins on the I/O header, passes
  through a 100Ω series resistor: five 8-pin SIPs of four isolated resistors.
  They limit the current into the VIA's clamp diodes from ESD, or from a
  printer on a different supply, when a cable is plugged in.
- Every VIA pin is an input after reset, so the outputs would float. The
  pull-ups hold `/STROBE`, `/AUTOFD`, `/INIT` and `/SELECTIN` inactive until
  software sets DDRA and DDRB.
- With no printer connected, the inputs read: BUSY = 1, PE = 1, `/ERROR` = 1
  and SELECT = 0. SELECT = 0 with BUSY = 1 means "no printer", so software
  waits or times out instead of sending data into nothing.
- To send a byte, write it to ORA at `$C04F` (the address that skips the
  handshake), then pull CA2 low and back high through the PCR. In CA2's pulse
  mode the strobe would fall on the same cycle that the data changes, which
  breaks the Centronics minimum of 0.5 µs data setup time; doing it in
  software at 1 MHz meets every Centronics minimum.
- Set CA1 to trigger on a falling edge (PCR bit 0 = 0). `/ACK` then sets IFR
  bit 1, so printing can be polled or interrupt-driven.

#### I/O Header

A 5-pin header carries the VIA pins the printer port doesn't use:

| Pin | Signal |
|-----|--------|
| 1   | PB7    |
| 2   | CB1    |
| 3   | CB2    |
| 4   | +5V    |
| 5   | GND    |

#### Timers

The timers need no extra wiring: they count PHI2, which is `CLK`. Two of their
modes use port B pins:

- With ACR bit 7 set, Timer 1 drives PB7 whatever DDRB says. That is why PB7
  goes to the header and not to the DB25.
- In pulse-counting mode, Timer 2 counts falling edges on PB6 (BUSY). PB6
  still reads normally either way.
- The shift register uses CB1 and CB2, which are also on the header.

In free-run mode, Timer 1's period is N + 2 cycles, so a latch value of 9998
gives a 100 Hz interrupt at 1 MHz. The emulator counts instructions instead of
cycles, so its timer intervals differ.

#### Firmware EEPROM

The firmware window, `$C400-$C5FF`, is a 28C256 wired like the serial card's:
A0-A8 come from the bus and its other address lines are tied to GND; `/CE` is
`/FW2`, `/OE` is NOT R/W from a 74HC04, and `/WE` is tied high.

### File I/O Device (slot 4)

The file I/O device that backs BASIC's `LOAD` and `SAVE` exists only in the
emulator. Real hardware could provide the same 16 registers with a
microcontroller and an SD card, but no such design exists yet. Its registers
are at `$C080-$C08F`; as on the other cards, A4 is not decoded, so they repeat
at `$C090-$C09F`. Slot 4 is empty on a board without one.

## CPU, Clock and Reset

| Item           | Part / connection                                                   |
|----------------|---------------------------------------------------------------------|
| CPU            | W65C02S                                                             |
| Clock          | 1 MHz oscillator drives `CLK` (emulator: roughly 1 MHz)             |
| Clock enable   | Oscillator EN (pin 1) on a 10K pull-up; a switch to GND stops `CLK` |
| CPU clock pins | PHI2 (pin 37) on `CLK`; PHI1O and PHI2O not connected               |
| Reset          | NE555 power-on timer plus a push button, driving `/RESET`           |
| `/IRQ`, `/NMI` | 3.3K pull-ups; all sources open-drain                               |
| RDY            | 3.3K pull-up, shared with the slots (not tied to +5V)               |
| `/SO`, BE      | Tied to +5V                                                         |

The W65C02S drives RDY low during `WAI`, so tying RDY straight to +5V would
short that output. The pull-up lets the CPU, or a slot card, pull it low.

`/RESET` goes to the CPU, both ACIAs, the VIA, both bank '273s, and every slot.

### Reset Circuit

A 555 in Schmitt-trigger mode, in the style of the Apple II and C64:

```
+5V --+---------------+------------ 555 pin 4 (/RESET), pin 8 (VCC)
      |               |
   C1 2.2uF (+ up)   SW2 reset button
      |               |
      |              R3 100R
      |               |
      +---------------+---+-------- 555 pins 2 (TRIG) and 6 (THRES)
      |                   |
   R4 100K            D2 1N4148 (cathode up, anode to GND)
      |                   |
GND --+-------------------+-------- 555 pin 1 (GND)

555 pin 5 (CONT) -- 10nF -- GND        555 pin 7 (DISCH) not connected
555 pin 3 (OUT) --|<-- /RESET          D1 1N4148, cathode to pin 3
                         |
                        3.3K to +5V
```

- At power-on C1 is empty, so pins 2 and 6 start at +5V, above 2/3 VCC, and the
  output holds `/RESET` low. C1 charges through R4; when pins 2 and 6 fall
  below 1/3 VCC the output goes high and the CPU starts. That takes about
  R4 x C1 x ln 3, or 0.25 s.
- The button empties C1 through R3, which limits the current, and the same
  delay follows its release. The RC and the 555's hysteresis remove contact
  bounce.
- D1 makes the output open-drain: the 555 can only pull `/RESET` low, and the
  3.3K pull-up takes it high.
- D2 clamps pins 2 and 6 at power-off, when the charged C1 would otherwise pull
  them to -5V. It also empties C1, so a quick power cycle still gives a full
  reset pulse.
- There is no brownout detection. An MCP130-475 on the same line would add it;
  both outputs are open-drain, so they can share `/RESET`.

## Indicators

| LED      | Wiring                                    | Lit when                            |
|----------|-------------------------------------------|-------------------------------------|
| Power    | +5V -> resistor -> LED -> GND             | +5V is present                      |
| Reset    | +5V -> resistor -> LED -> `/RESET`        | `/RESET` is held low                |
| POST 0-7 | POST '273 Q0-Q7 -> resistor -> LED -> GND | That bit of the last POST code is 1 |

- The reset LED needs no logic. While the CPU runs, both of its ends sit at
  +5V and it is dark; while the 555 or the button holds `/RESET` low, its
  current flows into the 555's output. It shows that power-on reset happened
  and was released.
- The POST register is a 74HC273 at `$C002`, write-only. Its clock is the
  '139 write half's Y2, and `/CLR` is on `/RESET`, so every POST LED goes dark
  at reset. Firmware writes a code at each stage of startup; if it hangs, the
  LEDs show the last stage it reached. The codes are up to the firmware.
- A read from `$C002` returns whatever is left on the data bus.
- The '139 decodes only A1-A0, so the three registers repeat every four bytes
  through `$C01F`. That is an accident of the decode, not part of the design:
  the addresses are reserved for future registers, and software must use only
  `$C000-$C002`. The emulator reads `$FF` from them and ignores writes.
- Use high-efficiency LEDs at about 2.5 mA, around 1.2K for red or green. Eight
  '273 outputs at that current stay well inside the 74HC package limit.
- A two-digit hex POST display would need hex-to-7-segment decoders, which are
  all obsolete, or a microcontroller. The expansion bus carries everything
  such a display needs, so it can be a card that latches writes to `$C002`
  alongside the LEDs.

## Power Supply

The main board runs from a 9V or 12V wall adapter through a 5V regulator.

```
jack center (+) --|>|--+---- IN   regulator   OUT ----+---- +5V
                1N5817 |            GND               |
                     22µF +          |              22µF +
                       |             |                |
jack sleeve (-) -------+-------------+----------------+---- GND
```

- The jack is a 5.5/2.1 mm barrel, center positive, the most common kind.
- The 1N5817 blocks a reversed (center-negative) adapter. It drops about 0.3V,
  which adds to the regulator's minimum input.
- The regulator footprint is a vertical TO-220 (pin 1 IN, pin 2 GND, pin 3
  OUT), which takes any of the regulators below.
- The board draws well under 300 mA without cards, so any of them is enough.

| Regulator                   | Input | Output   | Notes                                                 |
|-----------------------------|-------|----------|-------------------------------------------------------|
| LM7805 / L7805CV            | 7-35V | 5V, 1.5A | Linear; burns (Vin - 5V) x I as heat; heatsink at 12V |
| Recom R-78E5.0-1.0          | 8-28V | 5V, 1A   | Switching, about 93% efficient; no heatsink           |
| Murata OKI-78SR-5/1.5-W36-C | 7-36V | 5V, 1.5A | Switching, about 90% efficient; no heatsink           |

The two switching modules are drop-in replacements for the 7805. Their bodies
are deeper than a TO-220, so leave about 5 mm clear in front of the
regulator, and room for a clip-on heatsink if a 7805 runs from 12V.

One 22µF polymer capacitor (for example Würth 870055673002) on
each side meets all three regulators' requirements:

- The 7805 needs 0.33µF in and 0.1µF out.
- The Recom recommends 10µF in and 22µF out, and allows at most 220µF of load
  capacitance. That limit counts every capacitor on +5V, the bypass capacitors
  and the backplane included.
- The Murata wants a low-ESR 10-22µF capacitor at its input, rated at twice
  the input voltage, and needs nothing at its output.

A polymer capacitor's resistance also damps the ringing an all-ceramic input
gets when the adapter is plugged in live.

## Parts List

| Part                 | Qty  | Type                         | Job                                         |
|----------------------|------|------------------------------|---------------------------------------------|
| W65C02S              | 1    | CPU                          |                                             |
| AS6C4008-55PCN       | 1    | 512K SRAM                    | Main memory                                 |
| SST39SF040-70-4C-PHE | 1    | 512K flash                   | ROM                                         |
| 74HC138              | 1    | 3-to-8 line decoder          | `/SLOT_EN`                                  |
| 74HC688              | 1    | 8-bit comparator             | `/SYS_REG`                                  |
| 74HC00               | 1    | Quad 2-input NAND gate       | `/MEM_WE`, `/MEM_OE`, `/RAM_CE`, `/ROM_CE`  |
| 74HC32               | 1    | Quad 2-input OR gate         | System register enables, data buffer `DIR`  |
| 74HC04               | 1    | Hex inverter                 | `NOT R/W`, `RAM/ROM`, bit 7 (×2), `SYS_REG` |
| 74HC139              | 1    | Dual 2-to-4 line decoder     | System register selects                     |
| 74HC273              | 3    | Octal D flip-flop with clear | Window 1, window 2 and POST registers       |
| 74HC541              | 5    | Octal buffer, 3-state        | Window register readback (2), bus (3)       |
| 74HC245              | 1    | Octal bus transceiver        | Expansion data bus                          |
| 74HC153              | 3    | Dual 4-to-1 data selector    | PA14-PA18 and `ROM/RAM`                     |
| NE555 (or TLC555)    | 1    | Timer                        | Power-on and push-button reset              |
| Oscillator           | 1    | 1 MHz, enable on pin 1       | CPU clock                                   |
| 3.3K resistors       | 4    | Pull-ups                     | `/RESET`, `/IRQ`, `/NMI`, RDY               |
| LEDs                 | 10   | High efficiency              | Power, reset, POST (8)                      |
| 1.2K resistors       | 10   | LED current limit            | One per LED                                 |
| 2x20 box header      | 1    | Shrouded, keyed              | Expansion connector                         |
| 0.1µF ceramic        | 1/IC | Bypass capacitor             | One at each IC's power pins                 |
| 5V regulator         | 1    | TO-220 pinout                | See [Power Supply](#power-supply)           |
| 1N5817               | 1    | Schottky diode               | Reverse-polarity protection                 |
| 22µF polymer         | 2    | Radial, 25V or more          | Regulator input and output                  |
| Barrel jack          | 1    | 5.5/2.1 mm                   | Power input                                 |

Backplane and cards:

| Part               | Qty | Type                 | Job                                |
|--------------------|-----|----------------------|------------------------------------|
| 74HC138            | 2   | 3-to-8 line decoder  | `/FWn` and `/SLOTn`                |
| 10K resistors      | 8   | Pull-ups             | D0-D7                              |
| 2x20 box header    | 1   | Shrouded, keyed      | Slot 0                             |
| 2x20 pin socket    | 7   | Female, vertical     | Slots 1-7                          |
| 2x20 box header    | 1   | Right-angle, shroud  | One per card                       |
| 40-pin IDC cable   | 1   | Female-female ribbon | Main board to backplane            |
| W65C51N (or R6551) | 2   | ACIA                 | Serial card                        |
| MAX232             | 4   | RS-232 transceiver   | Serial card, two per port          |
| 28C256 (or 28C64B) | 2   | EEPROM               | Serial and parallel card firmware  |
| 74HC04             | 2   | Hex inverter         | Card selects and EEPROM /OE        |
| DE9 plug           | 2   | Male, right-angle    | Serial card ports                  |
| Oscillators        | 2   | 1.8432 MHz           | ACIA baud clock, one per ACIA      |
| W65C22N            | 1   | VIA                  | Parallel port card                 |
| DB25 socket        | 1   | Female, right-angle  | Printer port                       |
| 4.7K SIP network   | 1   | 9-pin, bussed        | Printer port pull-ups              |
| 100Ω SIP network   | 5   | 8-pin, 4 isolated    | Printer port series resistors      |
| 4.7K resistor      | 1   | Pull-down            | Printer port SELECT                |

## Emulator Differences

| Area             | Hardware                                                            | Emulator                                                  |
|------------------|---------------------------------------------------------------------|-----------------------------------------------------------|
| Unmapped `$Cxxx` | Empty slots read `$FF`; `$C003-$C01F` repeat `$C000-$C002` or float | Reads `$FF`, writes ignored                               |
| POST register    | `$C002` latches a code onto 8 LEDs                                  | Not implemented; writes ignored                           |
| Flash writes     | Ignored unless preceded by the unlock sequence                      | Program, erase and ID commands; busy time in instructions |
| Flash `/WE`      | Jumper can disable writes                                           | Always write-enabled                                      |
| VIA timers       | Count `CLK` cycles                                                  | Count instructions                                        |
| ACIA status      | W65C51N transmit bug                                                | Correct status                                            |
| File I/O device  | Not built                                                           | Slot 4                                                    |
| Card firmware    | EEPROMs at `$C200-$C3FF` and `$C400-$C5FF`                          | Not implemented; reads `$FF`                              |
| RTC card         | Planned for slot 3; not designed yet                                | Not implemented; slot 3 reads `$FF`                       |