v6502c
======

v6502c implements an emulated 6502 CPU in ANSI C.

The project is three layers: a portable CPU core (`src/v6502.c`), a set of
emulated peripherals (`src/devices.c`), and an example machine that wires them
together into an Apple II-inspired computer capable of running Microsoft BASIC.
All of it builds into `libv6502`, so you can embed just the CPU or the whole
machine.

## Building

```
$ make          # library, emulator, hello example, bin2woz
$ make test     # build and run the three test suites
$ make clean
```

Requirements:

- clang-18, or edit `CC` in the Makefile for gcc
- vasm6502 (oldstyle) — optional, for assembling the `.s` files
- cc65 — optional, for rebuilding the MS BASIC ROM

## Running

```
$ ./bin/v6502c <romfile> [scriptfile...]
```

The first argument is a ROM image in Wozmon format, loaded at `$D000`. Any
further arguments are monitor script files — plain text files of monitor
commands executed before the interactive prompt appears. Ready-made ones live in
`config/`.

With no script file, the emulator resets and runs the ROM immediately after a
two second pause, and you only reach the monitor prompt once the program halts
or you press Ctrl+C.

By default each ACIA is given its own pseudo-terminal, whose device name is
printed at startup. The monitor stays on stdin, so you drive the emulated
machine from one terminal and the debugger from another. To wire the primary
ACIA to stdin/stdout instead, comment out `#define __CREATE_PTYS__` in
`utils/cli.h` — but note that BASIC and the monitor then compete for the same
input.

## Running MS BASIC

Start the emulator with the BASIC startup script:

```
$ ./bin/v6502c rom/basic.woz config/basic
Loaded ROM: rom/basic.woz, Size: 12288 bytes ($D000 of ROM bank 0)
ACIA1 PTY: /dev/pts/8
ACIA2 PTY: /dev/pts/9
v6502c v1.0
Copyright (c) 2025, Andrew C. Young <andrew@vaelen.org>

Processing command-line script files...
Loading config/basic
```

Then connect a terminal to the first PTY:

```
$ tio /dev/pts/8
[11:42:25.405] Connected

WRITTEN BY WEILAND & GATES

TERMINAL WIDTH? 80

 48127 BYTES FREE


COPYRIGHT 1977 BY MICROSOFT CO.

OK
10 PRINT "HELLO WORLD"
20 GOTO 10
LIST

 10 PRINT "HELLO WORLD"
 20 GOTO 10
OK
RUN
HELLO WORLD
HELLO WORLD
HELLO WORLD

BREAK IN  10
OK
```

There is no `MEMORY SIZE?` prompt — this build skips the memory probe and uses a
fixed 48K.

`config/basic` enables `VERBOSE`, which logs every byte through the ACIA as
`[TX: ..]` / `[RX: ..]` on the monitor terminal. Delete that line from the script
for quiet operation.

To start BASIC by hand instead:

```
$ ./bin/v6502c rom/basic.woz
=> F01A R
```

## Emulator Commands

```
=> help
Commands:
  H | HELP         - show this help screen
  R | RESET        - reset CPU
  S | STEP         - step
  G | GO [10F0]    - start execution [at address 10F0 if provided]
  T | TRACE [10F0] - start execution and print all changes to CPU state
  V | VERBOSE      - toggle verbose output
  Q | QUIT         - quit

Working with Registers:
  ?         - print all register values
  PC [FFFF] - print or set the program counter
  A [FF]    - print or set the accumulator
  X [FF]    - print or set the X index register
  Y [FF]    - print or set the Y index register
  SR [FF]   - print or set the status register
  SP [FF]   - print or set the stack pointer
  CPU [6502|65C02] - print or set CPU variant for BCD behavior

Memory Access (Wozmon Compatible)
  FFFF            - print value at address FFFF
  FF00.FFFF       - print values of addresses FF00 to FFFF
  FFFF: FF [FE..] - set values starting at address FFFF
  FF00.FFFF: FF   - set addresses FF00 to FFFF to the value FF
  .FFFF           - print values from last used addresses to FFFF
  :FF [FE..]      - set the value FF starting at last used address
  10F0 R          - start execution at address 10F0 (alias for GO)

Data Import / Export:
  LOAD <FILENAME>           - Load Wozmon formatted data.
  SAVE 1000.10F0 <FILENAME> - Save data in Wozmon format.
  SAVEROM <FILENAME>        - Save the 512K flash as a raw binary.
  PROTECT 0200.02FF         - Protect RAM range from writes.
  UNPROTECT 0200.02FF       - Unprotect RAM range for writes.
```

Script files contain these same commands. Lines starting with `;` are comments.

## Memory Map

The default machine uses an Apple II-inspired memory layout:

| Address Range | Description                                     |
|---------------|-------------------------------------------------|
| `$0000-$00FF` | Zero page                                       |
| `$0100-$01FF` | Stack                                           |
| `$0200-$7FFF` | Fixed RAM (BASIC programs start at `$0400`)     |
| `$8000-$BFFF` | Window 1: RAM or ROM bank set by `$C000`        |
| `$C000-$C0FF` | I/O page: one 32-byte register window per slot  |
| `$C100-$C1FF` | Reserved                                        |
| `$C200-$CFFF` | Slot firmware: one 512-byte window per slot     |
| `$D000-$FFFF` | Window 2: RAM or ROM bank set by `$C001`        |

At reset, window 1 shows RAM bank 0 and window 2 shows ROM bank 0:

| Address Range | ROM bank 0 contents                             |
|---------------|-------------------------------------------------|
| `$D000-$F7FF` | BASIC ROM                                       |
| `$F800-$FFF9` | Extension ROM — line editor and I/O routines    |
| `$FFFA-$FFFB` | NMI vector                                      |
| `$FFFC-$FFFD` | RESET vector                                    |
| `$FFFE-$FFFF` | IRQ/BRK vector                                  |

Physical memory is 512K of RAM (32K fixed plus thirty 16K banks) and 512K of ROM
(thirty-two 16K banks). The ROM is an emulated SST39SF040 flash chip: software
can program and erase it with the chip's command sequences (see `Hardware.md`),
and other writes are ignored. The first argument supplies its initial contents:
a `.woz` file or a raw binary of 12K or less fills `$D000-$FFFF` of ROM bank 0,
and a larger raw binary is a whole-chip image of up to 512K. `SAVEROM <file>`
saves the flash as a 512K image to load next time. `PROTECT` and `UNPROTECT` are
a debugging aid for RAM.

### Bank Registers

| Address       | R/W | Contents                                   | Reset value   |
|---------------|-----|--------------------------------------------|---------------|
| `$C000`       | R/W | Window 1 bank (`$8000-$BFFF`)              | `$00` (RAM 0) |
| `$C001`       | R/W | Window 2 bank (`$C000-$FFFF`)              | `$80` (ROM 0) |

In a window register, bit 7 selects ROM (1) or RAM (0) and bits 4-0 select the
bank. Window 2's bottom 4K is hidden behind the slot space. `Hardware.md`
describes the hardware this follows, including the rules for switching window 2
safely.

### Expansion Slots

`$C000-$CFFF` holds the system registers and seven expansion slots, modeled on
the Apple II slot design. A device in slot *n* owns the 32-byte register window
at `$C000 + 32n` and may optionally supply firmware in the 512-byte window at
`$C000 + 512n`:

| Slot  | Registers     | Firmware      | Device                    |
|-------|---------------|---------------|---------------------------|
| —     | `$C000-$C01F` | (none)        | System registers (banks)  |
| 1     | `$C020-$C03F` | `$C200-$C3FF` | Two 6551 ACIAs (serial)   |
| 2     | `$C040-$C05F` | `$C400-$C5FF` | 6522 VIA                  |
| 3     | `$C060-$C07F` | `$C600-$C7FF` | Empty                     |
| 4     | `$C080-$C09F` | `$C800-$C9FF` | File I/O device           |
| 5     | `$C0A0-$C0BF` | `$CA00-$CBFF` | Empty                     |
| 6     | `$C0C0-$C0DF` | `$CC00-$CDFF` | Empty                     |
| 7     | `$C0E0-$C0FF` | `$CE00-$CFFF` | Empty                     |

Only `$C000-$C00F` holds system registers; `$C010-$C01F` and `$C100-$C1FF` are
reserved. A device with fewer than 32 registers repeats them through its
window.

Slot assignments are fixed; any empty slot is available for a custom device.
Slot space that no device decodes is reserved: it reads `$FF`, and writes to it
are ignored.

## Emulated Devices

### MOS 6551 ACIA

Two instances, both on the serial card in slot 1. The primary at `$C020`
carries the console; the secondary at `$C024` has no backing stream in the
default build and always reports that no data is ready. Each ACIA's registers
repeat every 8 bytes through `$C03F`, as on the hardware.

| Address | Register                                    |
|---------|---------------------------------------------|
| `$C020` | Data — receive on read, transmit on write   |
| `$C021` | Status on read, programmed reset on write   |
| `$C022` | Command                                     |
| `$C023` | Control                                     |

Status register bits:

| Bit | Mask  | Meaning                             |
|-----|-------|-------------------------------------|
| 0   | `$01` | Parity error                        |
| 1   | `$02` | Framing error                       |
| 2   | `$04` | Overrun                             |
| 3   | `$08` | RDRF — receive data register full   |
| 4   | `$10` | TDRE — transmit data register empty |
| 5   | `$20` | DCD                                 |
| 6   | `$40` | DSR                                 |
| 7   | `$80` | IRQ                                 |

### MOS 6522 VIA

Located at `$C040-$C04F`, with two 16-bit timers and interrupt support. The
registers repeat at `$C050-$C05F`.

| Address | Register                        |
|---------|---------------------------------|
| `$C040` | Port B                          |
| `$C041` | Port A                          |
| `$C042` | Data direction B                |
| `$C043` | Data direction A                |
| `$C044` | Timer 1 counter low             |
| `$C045` | Timer 1 counter high            |
| `$C046` | Timer 1 latch low               |
| `$C047` | Timer 1 latch high              |
| `$C048` | Timer 2 counter low             |
| `$C049` | Timer 2 counter high            |
| `$C04A` | Shift register                  |
| `$C04B` | Auxiliary control (timer modes) |
| `$C04C` | Peripheral control              |
| `$C04D` | Interrupt flag register         |
| `$C04E` | Interrupt enable register       |
| `$C04F` | Port A, no handshake            |

Timers count down once per instruction rather than once per clock cycle, since
the emulator is not cycle-accurate.

### File I/O Device

Located at `$C080-$C08F` (repeated at `$C090-$C09F`), this is a made-up device that gives MS BASIC `LOAD`
and `SAVE`. A filename is written one character at a time, then a command byte
opens, transfers, and closes the file.

| Address | Register                                  |
|---------|-------------------------------------------|
| `$C080` | Status on read, command on write          |
| `$C081` | Data — read a byte, or write a byte       |
| `$C082` | Filename index                            |
| `$C083` | Filename character at the current index   |

Commands written to `$C080`:

| Value | Command        |
|-------|----------------|
| `$00` | Reset / close  |
| `$01` | Open for read  |
| `$02` | Open for write |
| `$03` | Read byte      |
| `$04` | Write byte     |
| `$05` | Close file     |

Status bits read from `$C080`:

| Bit | Mask  | Meaning     |
|-----|-------|-------------|
| 0   | `$01` | File open   |
| 1   | `$02` | End of file |
| 2   | `$04` | Error       |
| 7   | `$80` | Ready       |

## Building the MS BASIC ROM

The ROM in `rom/basic.woz` is prebuilt, so this is only needed if you change the
BASIC sources. It is built from the msbasic project
(https://github.com/mist64/msbasic) and requires the cc65 toolchain.

```
$ cd msbasic && ./make.sh
$ cd .. && ./bin/bin2woz D000 msbasic/tmp/v6502c.bin > rom/basic.woz
```

This produces `msbasic/tmp/v6502c.bin`, a 12KB image that loads at `$D000`, plus
a `.lbl` label file.

Only files under `msbasic/versions/` and `msbasic/v6502c.cfg` are specific to
this project; everything else in `msbasic/` is shared with the other BASIC
variants and should not be edited. `versions/defines_v6502c.s` holds the zero
page and I/O addresses, and `v6502c.cfg` holds the ROM segment layout.

## Embedding

The CPU core has no notion of memory layout. Supply read and write callbacks and
it will run anything:

```c
#include <v6502.h>

byte mem[0x10000];

byte read(address a) { return mem[a]; }
void write(address a, byte b) { mem[a] = b; }

int main(void) {
    cpu c;
    cpu_init(&c);
    c.read = read;
    c.write = write;
    /* load a program, set the reset vector at $FFFC... */
    cpu_reset(&c);
    cpu_run(&c);
    return 0;
}
```

`cpu_run` executes until `cpu_halt()` is called. BRK does not stop the CPU — it
vectors through `$FFFE` as it does on real hardware. `cpu_irq()` and `cpu_nmi()`
raise interrupts, and `cpu_set_variant()` chooses between `CPU_6502` and
`CPU_65C02` decimal-mode flag behavior.

See `src/hello.c` for a complete example. It maps two addresses: `$FF00` as a
character device, and `$FF01` as a halt register whose write callback calls
`cpu_halt()`. `src/hello.s` writes to the latter to end the program.

## Testing

```
$ make test
```

Four suites, 128 tests: `tests/cputest.c` covers instructions, flags,
interrupts, and BCD mode for both CPU variants; `tests/devtest.c` covers the
three devices; `tests/addrtest.c` covers the address-range list used for write
protection; `tests/vmtest.c` covers the memory map, bank registers, and flash commands.

## Status

The full W65C02S instruction set is implemented, including decimal mode and
interrupts: the standard 6502 instructions plus BRA, STZ, PHX/PHY/PLX/PLY, TSB,
TRB, the BBR/BBS/RMB/SMB families, WAI and STP, and the `(zp)` and
`JMP (abs,X)` addressing modes. The unused opcodes are NOPs of the same length
as on the W65C02S. The CPU variant setting changes only the decimal-mode
overflow flag; the 65C02 instructions are available in both.

## Details

This project began as a port of my v6502 project, which is similar but is
written in Rust. The reason I wrote this new version in ANSI C was so that I
could use it as a component in retro computing projects for systems such as the
classic Macintosh. It is meant to be as portable as possible and to rely on the
C standard library as little as possible so that it can be ported to as wide a
variety of systems as possible.

The emulated CPU is not intended to be cycle accurate. It won't run demos very
well, but it should be able to execute things like msbasic or ehbasic without a
problem. It should also be helpful for learning 6502 assembly language
programming.

The CPU core is `src/v6502.c` and its header `src/v6502.h`. The example machine
is `src/vmachine.c` and the monitor is `src/monitor.c`; `utils/cli.c` ties them
together into the `bin/v6502c` binary. On a UNIX or UNIX-like operating system
(Linux, macOS, FreeBSD, etc.) running `make` should be all that is needed.

The code for v6502c has been released under the MIT license, which you will find
in `LICENSE` as well as at the top of each of the source files. This should make
it simple to include the library in your own projects.
