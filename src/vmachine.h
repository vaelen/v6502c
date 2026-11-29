#ifndef _VMACHINE_H_
#define _VMACHINE_H_

/**
 *
 * "vMachine" is an example implementation using the v6502c library
 * to emulate a 6502 CPU and its peripherals. It emulates a simple
 * computer similar to the Apple II but without graphics or sound.
 *
 * Copyright (c) 2025 Andrew C. Young
 *
 * Permission is hereby granted, free of charge, to any person
 * obtaining a copy of this software and associated documentation
 * files (the "Software"), to deal in the Software without
 * restriction, including without limitation the rights to use, copy,
 * modify, merge, publish, distribute, sublicense, and/or sell copies
 * of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be
 * included in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
 * NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS
 * BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
 * ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
 * CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 *
 */

#include <stdio.h>
#include <string.h>

#include <v6502.h>
#include <addrlist.h>
#include <devices.h>

/* Physical memory: 512K RAM and 512K ROM, 32 16K banks each. The top two RAM
 * banks are the fixed RAM at $0000-$7FFF. See Hardware.md. */
#define VMACHINE_BANK_SIZE        0x4000L
#define VMACHINE_BANKS            32
#define VMACHINE_RAM_SIZE         0x80000L
#define VMACHINE_ROM_SIZE         0x80000L

/* Window register format ($C000 = window 1, $C001 = window 2) */
#define VMACHINE_BANK_ROM         0x80   /* bit 7: 1 = ROM, 0 = RAM */
#define VMACHINE_BANK_NUM         0x1F   /* bits 4-0: bank number */
#define VMACHINE_W1_DEFAULT       0x00   /* RAM bank 0 */
#define VMACHINE_W2_DEFAULT       0x80   /* ROM bank 0 */

/* A ROM image of up to 12K covers $D000-$FFFF of ROM bank 0. A larger image
 * is a whole-chip image (up to 512K) loaded at flash offset 0. */
#define VMACHINE_ROM_START        0xD000
#define VMACHINE_ROM_IMAGE_SIZE   0x3000
#define VMACHINE_ROM_IMAGE_OFFSET 0x1000L

/* SST39SF040 command emulation. Busy times are in instructions (tick fires
 * once per instruction): about 1 MHz at ~3.5 cycles per instruction. */
#define VMACHINE_FLASH_MFR_ID     0xBF
#define VMACHINE_FLASH_DEV_ID     0xB7
#define VMACHINE_FLASH_SECTOR     0x1000L
#define VMACHINE_FLASH_PROG_TICKS  4L      /* ~14 us */
#define VMACHINE_FLASH_SECT_TICKS  5000L   /* ~18 ms */
#define VMACHINE_FLASH_CHIP_TICKS  20000L  /* ~70 ms */

/* Forward declaration for trace callback */
struct vmachine;

typedef struct vmachine {
  byte *ram;        /* VMACHINE_RAM_SIZE bytes */
  byte *rom;        /* VMACHINE_ROM_SIZE bytes */
  byte bank[2];     /* window registers: [0] = $C000, [1] = $C001 */
  byte *map[4];     /* base of the 16K block shown in each CPU region */
  bool map_rom[4];  /* TRUE if that region shows a ROM bank */
  byte flash_step;  /* position in a flash command sequence, 0 = idle */
  bool flash_id;    /* software ID mode */
  long flash_busy;  /* instructions until program/erase completes */
  byte flash_dq7;   /* DQ7 while busy: complement of data, 0 for erase */
  byte flash_dq6;   /* DQ6 toggle bit */
  address_range_list protected_ranges;
  cpu c;
  cpu prevc;

  /* Emulated devices */
  acia_t *acia1;   /* Primary serial: stdin/stdout */
  acia_t *acia2;   /* Secondary serial: disconnected */
  via_t *via;      /* VIA with timers */
  fileio_t *fio;   /* File I/O device */

  /* Optional trace callback - called each tick when V6502C_TRACE is set */
  void (*trace_fn)(struct vmachine *machine, cpu *prevc, cpu *c);
} vmachine_t;

typedef struct vmachine_config {
  byte *rom_data;
  size_t rom_size;
  FILE *acia1_input;
  FILE *acia1_output;
  FILE *acia2_input;
  FILE *acia2_output;
} vmachine_config_t;

/* Machine lifecycle functions */
int init_vmachine(vmachine_t *machine, vmachine_config_t *config);
void cleanup_vmachine(vmachine_t *machine);

/* Restore the power-on bank configuration, then reset the CPU. Use this
 * instead of cpu_reset() so the reset vector comes from ROM bank 0. */
void vmachine_reset(vmachine_t *machine);

/* Machine I/O functions (for CPU callbacks) */
void machine_tick(vmachine_t *machine);
byte machine_read(vmachine_t *machine, address a);
void machine_write(vmachine_t *machine, address a, byte b);

/* Memory protection functions */
void add_protected_range(vmachine_t *machine, address_range ar);
void remove_protected_range(vmachine_t *machine, address_range ar);
bool is_address_protected(address_range_list *list, address a);

#endif
