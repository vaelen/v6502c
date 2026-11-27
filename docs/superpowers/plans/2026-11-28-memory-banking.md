# Memory Banking Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace vMachine's flat 64K memory with 128K RAM + 128K ROM, mapped through two 16K bank windows controlled by registers in slot 0, with ROM banks read-only.

**Architecture:** `vmachine_t` gets heap-allocated `ram` and `rom` arrays and a four-entry map (one pointer and one read-only flag per 16K CPU region). `machine_read`/`machine_write` decode `$C000-$CFFF` as slot space and send everything else through the map. Writes to `$C000`/`$C001` change the window registers and rebuild the map. Write protection for ROM comes from the map, so the config scripts no longer issue `PROTECT`.

**Tech Stack:** ANSI C (`clang-18 -ansi -Wpedantic`), Make, vasm6502 (for `programs/iotest.s`), the existing pass/fail test style from `tests/devtest.c`.

**Spec:** `Hardware.md`, sections "Memory Map", "Expansion Slots" and "Memory Banking", plus its "Emulator Differences" table.

## Global Constraints

- ANSI C only: declarations at the top of blocks, `/* */` comments, no `//`, no `stdint.h`.
- Sizes and offsets of 64K or more are `long` constants (`0x20000L`) and `unsigned long` arithmetic, so the code still works where `int` is 16 bits.
- RAM is `0x20000L` bytes; ROM is `0x20000L` bytes; a bank is `0x4000` bytes.
- RAM block layout: banks 0-5 at blocks 0-5; CPU `$0000-$3FFF` is block 6, `$4000-$7FFF` is block 7.
- Window register format: bit 7 = ROM, bits 2-0 = bank; all 8 bits are stored and read back as written.
- Reset values: `$C000` = `$00`, `$C001` = `$80`. `$C002` always reads `$86`.
- **ROM banks are read-only.** A CPU write to a region whose window register has bit 7 set is ignored. With `V6502C_VERBOSE` set it prints `Write to ROM address %04X ignored` to `stderr`.
- The `PROTECT` list stays as a monitor debugging feature that applies to RAM, but nothing in `config/` uses it. `init_vmachine` adds no ranges.
- Any address in `$C000-$CFFF` that no device decodes reads `$FF` and ignores writes. This includes `$C003-$C00F`, the unused bytes of every register window, and all firmware pages.
- The ROM image loaded by `cli.c` (`$D000-$FFFF`, 12K) goes into ROM bank 0 at offset `0x1000`. It is the only way to put data in ROM.
- Do not change files under `msbasic/`.

## Review Focus

1. **Scripts that write into ROM now do nothing.** `config/basic`, `config/iotest` and `config/memdump` all `LOAD` a `.woz` file, and two of them patch `$FFFE`. Running `config/iotest` with `rom/basic.woz` used to replace the ROM; now the ROM must be the first command-line argument. Task 3 removes those lines and fixes the docs. The Task 3 runs check that the vectors come from the ROM images.
2. **RESET after software switched banks.** A monitor `RESET` must restore `$C000`/`$C001` before the CPU fetches the reset vector, or the machine boots from whatever RAM was in window 2. Covered by `test_vmachine_reset_restores` (Task 2).
3. **Writes to unmapped slot space must not reach the hidden 4K of the window 2 bank.** Covered by `test_unmapped_slot_space` (Task 1).
4. **A register write takes effect on the very next access**, including read-only status and when both windows show the same bank. Covered by `test_window_aliasing` and `test_window1_rom_bank` (Task 2).
5. **A ROM image shorter than 12K, or empty**, leaves the rest of ROM zeroed, not garbage. Covered by `test_empty_rom_image` (Task 1).

---

### Task 1: Physical memory and the bank map

**Files:**
- Modify: `src/vmachine.h` (constants, `vmachine_t`, `init_vmachine` signature)
- Modify: `src/vmachine.c` (`machine_read`, `machine_write`, `init_vmachine`, `cleanup_vmachine`)
- Modify: `utils/cli.c:287` (ROM buffer size constant) and `utils/cli.c:342` (check the init result)
- Create: `tests/vmtest.c`
- Modify: `Makefile` (add `vmtest` target and add it to `test`)

**Interfaces:**
- Produces, in `src/vmachine.h`:
  ```c
  #define VMACHINE_BANK_SIZE        0x4000L
  #define VMACHINE_RAM_SIZE         0x20000L
  #define VMACHINE_ROM_SIZE         0x20000L
  #define VMACHINE_RAM_BANKS        6
  #define VMACHINE_ROM_BANKS        8
  #define VMACHINE_BANK_ROM         0x80   /* bit 7 of a window register */
  #define VMACHINE_BANK_NUM         0x07   /* bits 2-0 */
  #define VMACHINE_W1_DEFAULT       0x00
  #define VMACHINE_W2_DEFAULT       0x80
  #define VMACHINE_ROM_START        0xD000
  #define VMACHINE_ROM_IMAGE_SIZE   0x3000 /* replaces the old VMACHINE_ROM_SIZE */
  #define VMACHINE_ROM_IMAGE_OFFSET 0x1000L /* where $D000 falls in ROM bank 0 */
  ```
  `VMACHINE_RAM_START` and the old 64K `mem[]` field are removed.
- New `vmachine_t` fields, replacing `mem`:
  ```c
  byte *ram;        /* VMACHINE_RAM_SIZE bytes */
  byte *rom;        /* VMACHINE_ROM_SIZE bytes */
  byte bank[2];     /* window registers: [0] = $C000, [1] = $C001 */
  byte *map[4];     /* base of the 16K block shown in each CPU region */
  bool map_rom[4];  /* TRUE if that region shows a ROM bank */
  ```
- `int init_vmachine(vmachine_t *machine, vmachine_config_t *config);` returns 0, or -1 if allocation fails (it frees anything it allocated before returning).
- `static void vmachine_remap(vmachine_t *machine);` in `vmachine.c`, rebuilding `map` and `map_rom` from `bank`. Task 2 calls it.

- [ ] **Step 1: Write the failing tests in `tests/vmtest.c`**

Copy the `pass`/`fail`/counter scaffolding and the `main` summary from `tests/devtest.c`. Add a helper `static void setup(vmachine_t *m, byte *image, size_t size)` that zeroes a `vmachine_config_t`, sets `rom_data`/`rom_size`, leaves all four ACIA `FILE *` fields `NULL`, and calls `init_vmachine`. Every test calls `cleanup_vmachine` at the end. Use a 12K image whose byte *i* is `(byte)(i * 7 + 1)`.

```c
test_rom_image_in_bank0:       machine_read(m, 0xD000) == image[0];
                               machine_read(m, 0xFFFC) == image[0x2FFC];
                               m->rom[0x1000] == image[0]
test_fixed_ram_rw:             write 0x0000 = 0x11, 0x7FFF = 0x22;
                               reads return them; m->ram[0x18000L] == 0x11;
                               m->ram[0x1FFFFL] == 0x22
test_window1_default_ram_bank0: write 0x8000 = 0x33, 0xBFFF = 0x34;
                               m->ram[0] == 0x33; m->ram[0x3FFF] == 0x34
test_rom_bank_read_only:       write 0xD000 = 0x99 and 0xFFFE = 0x1B;
                               m->rom[0x1000] == image[0];
                               m->rom[0x3FFE] == image[0x2FFE];
                               machine_read(m, 0xFFFE) == image[0x2FFE]
test_protect_blocks_ram_write: add_protected_range 0200-02FF; write 0x0200 = 0x5A;
                               machine_read(m, 0x0200) == 0
test_unmapped_slot_space:      machine_read of 0xC003, 0xC014, 0xC050, 0xC100,
                               0xCFFF each == 0xFF; write 0xC100 = 0x12 and
                               0xCFFF = 0x13; reads still 0xFF;
                               m->rom[0x0100] == 0 and m->rom[0x0FFF] == 0
test_empty_rom_image:          setup with size 0; machine_read(m, 0xD000) == 0;
                               machine_read(m, 0xFFFF) == 0
```

`0xC003` reads `$FF` in this task because slot 0 doesn't exist yet. Task 2 keeps it at `$FF`.

- [ ] **Step 2: Add the Makefile target and run the tests to verify they fail**

Add `vmtest: bin/vmtest`, a `bin/vmtest` rule modeled on `bin/devtest` (depends on `tests/vmtest.c src/vmachine.h`), and `./bin/vmtest` as the last line of `test`.

Run: `make bin/vmtest`
Expected: compile errors for `ram`, `rom` and `VMACHINE_ROM_IMAGE_SIZE`.

- [ ] **Step 3: Implement the map**

- `init_vmachine`: `calloc` both arrays, so unloaded ROM and fresh RAM read 0. Copy at most `VMACHINE_ROM_IMAGE_SIZE` bytes of the image to `rom + VMACHINE_ROM_IMAGE_OFFSET`. Set `bank[0]`/`bank[1]` to the defaults and call `vmachine_remap`. Keep the existing device creation.
- `vmachine_remap`:
  - Fixed regions: `map[0] = ram + 6 * VMACHINE_BANK_SIZE`, `map[1] = ram + 7 * VMACHINE_BANK_SIZE`, with `map_rom[0]` and `map_rom[1]` FALSE.
  - Window regions: `map[2]` and `map[3]` come from `bank[0]` and `bank[1]`. A register with bit 7 set picks `rom + n * VMACHINE_BANK_SIZE` and sets `map_rom` TRUE; otherwise it picks `ram + n * VMACHINE_BANK_SIZE`. Here `n = reg & VMACHINE_BANK_NUM`.
- `machine_read`: if `a` is in `$C000-$CFFF`, run the existing four device checks, then return `0xFF`. Otherwise return `map[a >> 14][a & 0x3FFF]`.
- `machine_write`: same split. Slot space falls through to "ignore" after the device checks. Outside slot space:
  1. If `map_rom[a >> 14]` is set, ignore the write and print the verbose message.
  2. Then do the existing protection check.
  3. Then store through the map.
- `cleanup_vmachine`: `free` both arrays.
- `cli.c`: size `rom_data` with `VMACHINE_ROM_IMAGE_SIZE`. If `init_vmachine` returns non-zero, print `Error: Unable to allocate machine memory` to `stderr` and return 1.

- [ ] **Step 4: Run all tests to verify they pass**

Run: `make && make test`
Expected: no compiler warnings; `vmtest` reports 7 passed, 0 failed; the other three suites still pass.

- [ ] **Step 5: Commit**

```bash
git add src/vmachine.h src/vmachine.c utils/cli.c tests/vmtest.c Makefile
git commit -m "Replace flat 64K memory with banked 128K RAM and read-only ROM"
```

### Task 2: Slot 0 bank registers and machine reset

**Files:**
- Modify: `src/vmachine.h`, `src/vmachine.c`
- Modify: `tests/vmtest.c`

**Interfaces:**
- Consumes: `vmachine_remap`, `bank[2]`, `map_rom[4]`, the constants from Task 1.
- Produces: `void vmachine_reset(vmachine_t *machine);`. It sets `bank` to `VMACHINE_W1_DEFAULT`/`VMACHINE_W2_DEFAULT`, calls `vmachine_remap`, then `cpu_reset(&machine->c)`. Task 3 calls it.
- Slot 0 decode, inside the `$C000-$CFFF` branch of `machine_read`/`machine_write`:

  | Address       | Read                      | Write                       |
  |---------------|---------------------------|-----------------------------|
  | `$C000`       | `bank[0]`                 | `bank[0] = b`, remap        |
  | `$C001`       | `bank[1]`                 | `bank[1] = b`, remap        |
  | `$C002`       | `0x86`                    | ignored                     |
  | `$C003-$C00F` | `0xFF`                    | ignored                     |

  Build `$86` from `(VMACHINE_ROM_BANKS << 4) | VMACHINE_RAM_BANKS`, not as a literal.

- [ ] **Step 1: Write the failing tests**

`vmachine_reset` calls `cpu_reset`, which reads the reset vector through `m->c.read`. In `vmtest.c`, add a `static vmachine_t *g_m` plus `_read`/`_write` wrappers like those in `utils/cli.c`, and have `setup` assign them to `m->c.read`/`m->c.write`.

```c
test_bank_register_defaults:   reads of 0xC000, 0xC001, 0xC002 == 0x00, 0x80, 0x86
test_window1_ram_bank:         write 0xC000 = 0x03; write 0x8000 = 0x55;
                               m->ram[3 * 0x4000L] == 0x55;
                               machine_read(m, 0xC000) == 0x03
test_window1_rom_bank:         m->rom[5 * 0x4000L] = 0x66; write 0xC000 = 0x85;
                               machine_read(m, 0x8000) == 0x66;
                               write 0x8000 = 0x00; m->rom[5 * 0x4000L] == 0x66
test_window2_ram_bank:         write 0xC001 = 0x02; write 0xFFFE = 0x77;
                               m->ram[2 * 0x4000L + 0x3FFE] == 0x77
test_window_aliasing:          write 0xC000 = 0x02 and 0xC001 = 0x02;
                               write 0x9000 = 0x88; machine_read(m, 0xD000) == 0x88
test_ram_bank6_aliases_fixed:  write 0xC000 = 0x06; write 0x8000 = 0x99;
                               machine_read(m, 0x0000) == 0x99
test_register_full_byte:       write 0xC000 = 0x0B; machine_read(m, 0xC000) == 0x0B;
                               write 0x8000 = 0x42; m->ram[3 * 0x4000L] == 0x42
test_counts_read_only:         write 0xC002 = 0x00; machine_read(m, 0xC002) == 0x86
test_slot0_reserved:           reads of 0xC003 and 0xC00F == 0xFF
test_vmachine_reset_restores:  write 0xC000 = 0x03 and 0xC001 = 0x01;
                               vmachine_reset(m); reads of 0xC000/0xC001 ==
                               0x00/0x80; machine_read(m, 0xD000) == image[0];
                               m->c.pc == image[0x2FFC] | (image[0x2FFD] << 8)
```

Check the PC field name in `src/v6502.h` before writing the last assertion.

- [ ] **Step 2: Run the tests to verify they fail**

Run: `make bin/vmtest && ./bin/vmtest`
Expected: link error for `vmachine_reset`. Once that's stubbed, the register tests fail on `0xFF` reads.

- [ ] **Step 3: Implement the slot 0 decode and `vmachine_reset`**

Put the slot 0 check first in the slot-space branch (`(a & 0xFFF0) == 0xC000`) and switch on `a & 0x0F`.

- [ ] **Step 4: Run all tests to verify they pass**

Run: `make test`
Expected: `vmtest` reports 17 passed, 0 failed; the other suites still pass.

- [ ] **Step 5: Commit**

```bash
git add src/vmachine.h src/vmachine.c tests/vmtest.c
git commit -m "Add slot 0 bank registers and vmachine_reset"
```

### Task 3: Wire up reset, drop `PROTECT` from the configs, update the docs

**Files:**
- Modify: `src/monitor.c:394` (`RESET` command)
- Modify: `utils/cli.c:366` (no-script startup)
- Modify: `config/basic`, `config/iotest`, `config/memdump`
- Modify: `programs/iotest.s`, regenerate `rom/iotest.woz`
- Modify: `Overview.md`, `README.md`, `AGENTS.md`

**Interfaces:**
- Consumes: `vmachine_reset` from Task 2.

- [ ] **Step 1: Replace both `cpu_reset` calls with `vmachine_reset(machine)` / `vmachine_reset(&machine)`**

- [ ] **Step 2: Remove ROM writes from the config scripts**

- `config/basic`: delete the `LOAD rom/basic.woz` line, the `FFFE: 1B F0` line and its "Start execution at COLD_START" comment, and both `PROTECT` lines. Keep `VERBOSE`, `RESET`, `GO`.
  - The `$FFFE` patch is a bug, not a feature. `$F01B` is the operand byte of the `LDA #` at `PR_WRITTEN_BY` (`$F01A`). The ROM's own IRQ vector, `$F01A`, is correct.
- `config/iotest`: delete the `LOAD rom/iotest.woz` line, the `FFFE: 00 D0` line and both `PROTECT` lines.
- `config/memdump`: delete the `LOAD rom/basic.woz` line and its comment.

- [ ] **Step 3: Put all three vectors in `programs/iotest.s`**

Replace the `.org $FFFC` block with `.org $FFFA` followed by three `.word START` lines, for NMI, RESET and IRQ. Rebuild with `make rom/iotest.woz`.

- [ ] **Step 4: Verify the ROM images carry their own vectors**

Run:
```bash
make && ./bin/v6502c rom/basic.woz <(printf 'C000.C002\nFFFA.FFFF\nC100\nQUIT\n')
./bin/v6502c rom/iotest.woz <(printf 'FFFA.FFFF\nQUIT\n')
```
Expected:
- First run: the `C000` row shows `00 80 86`; the `FFF0` row (the monitor prints 16-byte rows) ends with `1A F0 1A F0 1A F0`; `C100` shows `FF`.
- Second run: the `FFF0` row ends with `00 D0 00 D0 00 D0`.

- [ ] **Step 5: Verify ROM is read-only and RESET restores the banks**

Run:
```bash
./bin/v6502c rom/basic.woz <(printf 'FFFE: 12 34\nFFFE.FFFF\nC001: 02\nRESET\nC001\nQUIT\n')
```
Expected: `FFFE.FFFF` still shows `1A F0`, and `C001` reads `80` after `RESET`.

- [ ] **Step 6: Verify BASIC still runs**

Run: `./bin/v6502c rom/basic.woz config/basic`, attach `tio` to the first PTY it prints, and type `PRINT 2+2`.
Expected: `4`, then `OK`. This step needs a person at the terminal; if none is available, record it as not run.

- [ ] **Step 7: Update the docs**

In all three files:
- **Memory map:** `$8000-$BFFF` is window 1 and `$D000-$FFFF` is window 2 (both set by slot 0). Slot 0's row says "Bank control". RAM is described as 32K fixed plus 6 × 16K banks.
- **ROM protection:** replace every statement that ROM is read-only because of `PROTECT` commands in `config/*` with: ROM banks are read-only, and `PROTECT` is a monitor debugging aid for RAM.
- **Unmapped slot space:** replace every statement that it "behaves as RAM" with "reads `$FF`, writes are ignored".
- **Links:** point to `Hardware.md` for register details and the hardware design.

Also:
- `README.md`: the sample session at line 108 shows `PROTECT D000.FFFF`. Change it to a RAM range, or drop it.
- `AGENTS.md`:
  - Replace the "ROM is not decoded, it is protected" and "`vmachine_t.mem` is a flat 64K array" gotchas with the `ram`/`rom`/`map` description.
  - Add `./bin/v6502c rom/iotest.woz config/iotest` to the Running block.
  - Add `tests/vmtest.c` to the Test Suite list.
  - Note that `RESET` must go through `vmachine_reset`, not `cpu_reset`, or the bank registers are not restored.
  - Note that config scripts cannot change ROM: the ROM image comes only from the first command-line argument.
- `Overview.md`:
  - Remove the "redundant `LOAD`" sentence from the Running BASIC section, and describe `config/basic` without the vector patch.
  - Add `Hardware.md` to the project tree.
  - Update the test counts table.

- [ ] **Step 8: Run the full suite one more time**

Run: `make clean && make && make test`
Expected: no warnings, all four suites pass.

- [ ] **Step 9: Commit**

```bash
git add src/monitor.c utils/cli.c config/ programs/iotest.s rom/iotest.woz Overview.md README.md AGENTS.md
git commit -m "Reset bank registers on RESET; drop PROTECT from configs; document banked memory"
```
