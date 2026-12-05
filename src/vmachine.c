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

#include <stdlib.h>

#include "vmachine.h"

void machine_tick(vmachine_t *machine) {
  /* Update VIA timers */
  if (machine->via != NULL) {
    via_tick(machine->via);
  }

  /* Count down a flash program or erase */
  if (machine->flash_busy > 0) {
    machine->flash_busy--;
  }

  /* Call trace callback if tracing is enabled */
  if (V6502C_TRACE && machine->trace_fn != NULL) {
    machine->trace_fn(machine, &machine->prevc, &machine->c);
    machine->prevc = machine->c;
  }
}

/* Rebuild the CPU-region map from the window registers. */
static void vmachine_remap(vmachine_t *machine) {
  int i;
  byte reg;
  unsigned long offset;

  /* Fixed RAM lives in the top two physical blocks */
  machine->map[0] = machine->ram + (VMACHINE_BANKS - 2) * VMACHINE_BANK_SIZE;
  machine->map[1] = machine->ram + (VMACHINE_BANKS - 1) * VMACHINE_BANK_SIZE;
  machine->map_rom[0] = FALSE;
  machine->map_rom[1] = FALSE;

  for (i = 0; i < 2; i++) {
    reg = machine->bank[i];
    offset = (unsigned long)(reg & VMACHINE_BANK_NUM) * VMACHINE_BANK_SIZE;
    if (reg & VMACHINE_BANK_ROM) {
      machine->map[2 + i] = machine->rom + offset;
      machine->map_rom[2 + i] = TRUE;
    } else {
      machine->map[2 + i] = machine->ram + offset;
      machine->map_rom[2 + i] = FALSE;
    }
  }
}

/* Flash read at physical offset pa. While busy, returns status (DQ7 and the
 * toggling DQ6), as the real chip does for every address. */
static byte flash_read(vmachine_t *machine, unsigned long pa) {
  if (machine->flash_busy > 0) {
    machine->flash_dq6 ^= 0x40;
    return (byte)(machine->flash_dq7 | machine->flash_dq6);
  }
  if (machine->flash_id) {
    return (pa & 1) ? VMACHINE_FLASH_DEV_ID : VMACHINE_FLASH_MFR_ID;
  }
  return machine->rom[pa];
}

/* Flash write at physical offset pa: one bus cycle of a command sequence.
 * Commands decode flash A14-A0 only, so any odd bank supplies $5555 and any
 * even bank $2AAA. A write that breaks a sequence returns to idle. */
static void flash_write(vmachine_t *machine, unsigned long pa, byte b) {
  unsigned long cmd = pa & 0x7FFF;
  byte step = machine->flash_step;

  machine->flash_step = 0;
  if (machine->flash_busy > 0) {
    return;
  }
  switch (step) {
  case 0:
  case 3:
    if (cmd == 0x5555 && b == 0xAA) {
      machine->flash_step = (byte)(step + 1);
    } else if (step == 0 && b == 0xF0) {
      machine->flash_id = FALSE;
    }
    break;
  case 1:
  case 4:
    if (cmd == 0x2AAA && b == 0x55) {
      machine->flash_step = (byte)(step + 1);
    }
    break;
  case 2:
    if (cmd != 0x5555) {
      break;
    }
    if (b == 0xA0) {
      machine->flash_step = 6;
    } else if (b == 0x80) {
      machine->flash_step = 3;
    } else if (b == 0x90) {
      machine->flash_id = TRUE;
    } else if (b == 0xF0) {
      machine->flash_id = FALSE;
    }
    break;
  case 5:
    if (b == 0x30) {
      memset(machine->rom + (pa & ~(VMACHINE_FLASH_SECTOR - 1)), 0xFF,
             (size_t)VMACHINE_FLASH_SECTOR);
      machine->flash_busy = VMACHINE_FLASH_SECT_TICKS;
      machine->flash_dq7 = 0;
    } else if (b == 0x10 && cmd == 0x5555) {
      memset(machine->rom, 0xFF, (size_t)VMACHINE_ROM_SIZE);
      machine->flash_busy = VMACHINE_FLASH_CHIP_TICKS;
      machine->flash_dq7 = 0;
    }
    break;
  case 6:
    /* Programming can only clear bits */
    machine->rom[pa] &= b;
    machine->flash_busy = VMACHINE_FLASH_PROG_TICKS;
    machine->flash_dq7 = (byte)(~b & 0x80);
    break;
  }
}

/* Physical flash offset of a CPU address in a ROM-mapped region. */
static unsigned long flash_offset(vmachine_t *machine, address a) {
  return (unsigned long)(machine->map[a >> 14] - machine->rom) + (a & 0x3FFF);
}

/* True for the slot space at $C000-$CFFF. */
static bool is_slot_space(address a) {
  return a >= 0xC000 && a <= 0xCFFF;
}

/* Slot number of a register window address: slot n owns $C000 + 32n.
   Slot 0 is the system registers at $C000-$C01F. */
static int slot_of(address a) {
  return (a >> 5) & 0x07;
}

/* The serial card in slot 1: ACIA #1 at $C020 and ACIA #2 at $C024,
   each repeated every 8 bytes through $C03F. */
static acia_t *slot1_acia(vmachine_t *machine, address a) {
  return (a & 0x04) ? machine->acia2 : machine->acia1;
}

/* System registers (bank control): $C000-$C00F. */
static byte bank_read(vmachine_t *machine, byte reg) {
  switch (reg) {
  case 0x00:
  case 0x01:
    return machine->bank[reg];
  default:
    return 0xFF;
  }
}

static void bank_write(vmachine_t *machine, byte reg, byte b) {
  if (reg == 0x00 || reg == 0x01) {
    machine->bank[reg] = b;
    vmachine_remap(machine);
  }
  /* $C002-$C00F are reserved */
}

byte machine_read(vmachine_t *machine, address a) {
  if (is_slot_space(a)) {
    /* System registers, bank control: $C000-$C00F */
    if ((a & 0xFFF0) == 0xC000) {
      return bank_read(machine, (byte)(a & 0x0F));
    }
    /* Register windows: 32 bytes per slot below $C100 */
    if (a < 0xC100) {
      switch (slot_of(a)) {
      case 1: /* Serial card: A2 selects the ACIA, A3-A4 are not decoded */
        return acia_read(slot1_acia(machine, a), (byte)(a & 0x03));
      case 2: /* VIA, A4 not decoded */
        return via_read(machine->via, (byte)(a & 0x0F));
      case 4: /* File I/O, A4 not decoded */
        return fileio_read(machine->fio, (byte)(a & 0x0F));
      }
    }
    /* Nothing decodes this address */
    return 0xFF;
  }
  if (machine->map_rom[a >> 14]) {
    return flash_read(machine, flash_offset(machine, a));
  }
  return machine->map[a >> 14][a & 0x3FFF];
}

void machine_write(vmachine_t *machine, address a, byte b) {
  if (is_slot_space(a)) {
    /* System registers, bank control: $C000-$C00F */
    if ((a & 0xFFF0) == 0xC000) {
      bank_write(machine, (byte)(a & 0x0F), b);
    }
    /* Register windows: 32 bytes per slot below $C100 */
    else if (a < 0xC100) {
      switch (slot_of(a)) {
      case 1: /* Serial card: A2 selects the ACIA, A3-A4 are not decoded */
        acia_write(slot1_acia(machine, a), (byte)(a & 0x03), b);
        break;
      case 2: /* VIA, A4 not decoded */
        via_write(machine->via, (byte)(a & 0x0F), b);
        break;
      case 4: /* File I/O, A4 not decoded */
        fileio_write(machine->fio, (byte)(a & 0x0F), b);
        break;
      }
    }
    /* Writes nothing decodes are ignored */
    return;
  }
  if (machine->map_rom[a >> 14]) {
    flash_write(machine, flash_offset(machine, a), b);
    return;
  }
  if (is_address_protected(&machine->protected_ranges, a)) {
    /* Address is write-protected */
    if (V6502C_VERBOSE) {
      fprintf(stderr, "Write to protected address %04X ignored\n", a);
    }
    return;
  }
  machine->map[a >> 14][a & 0x3FFF] = b;
}

/* Add a protected memory range where writes are ignored. */
void add_protected_range(vmachine_t *machine, address_range ar) {
  add_address_range(&machine->protected_ranges, ar);
}

/* Remove a protected memory range, allowing writes. */
void remove_protected_range(vmachine_t *machine, address_range ar) {
  remove_address_range(&machine->protected_ranges, ar);
}

/* Check if an address is within any protected memory range. */
bool is_address_protected(address_range_list *list, address a) {
  return is_address_in_range_list(list, a);
}

/* Initialize the virtual machine instance. Returns 0, or -1 if memory
 * could not be allocated. */
int init_vmachine(vmachine_t *machine, vmachine_config_t *config) {
  size_t image_size;

  /* Allocate physical memory, zeroed */
  machine->ram = (byte *)calloc((size_t)VMACHINE_RAM_SIZE, 1);
  machine->rom = (byte *)calloc((size_t)VMACHINE_ROM_SIZE, 1);
  if (machine->ram == NULL || machine->rom == NULL) {
    free(machine->ram);
    free(machine->rom);
    machine->ram = NULL;
    machine->rom = NULL;
    return -1;
  }

  /* Initialize protected address ranges */
  init_address_range_list(&machine->protected_ranges);

  /* Create device instances */
  machine->acia1 = acia_create(config->acia1_input, config->acia1_output);
  machine->acia2 = acia_create(config->acia2_input, config->acia2_output);
  machine->via = via_create();
  machine->fio = fileio_create();
  machine->trace_fn = NULL;

  cpu_init(&machine->c);

  /* Blank flash reads $FF. Up to 12K of image goes into ROM bank 0, where
   * window 2 shows it at $D000; a larger image is the whole chip. */
  memset(machine->rom, 0xFF, (size_t)VMACHINE_ROM_SIZE);
  machine->flash_step = 0;
  machine->flash_id = FALSE;
  machine->flash_busy = 0;
  machine->flash_dq7 = 0;
  machine->flash_dq6 = 0;
  image_size = config->rom_size;
  if (config->rom_data != NULL && image_size > VMACHINE_ROM_IMAGE_SIZE) {
    if (image_size > (size_t)VMACHINE_ROM_SIZE) {
      image_size = (size_t)VMACHINE_ROM_SIZE;
    }
    memcpy(machine->rom, config->rom_data, image_size);
  } else if (config->rom_data != NULL && image_size > 0) {
    memcpy(machine->rom + VMACHINE_ROM_IMAGE_OFFSET, config->rom_data, image_size);
  }

  /* Power-on bank configuration */
  machine->bank[0] = VMACHINE_W1_DEFAULT;
  machine->bank[1] = VMACHINE_W2_DEFAULT;
  vmachine_remap(machine);

  return 0;
}

/* Restore the power-on bank configuration, then reset the CPU. */
void vmachine_reset(vmachine_t *machine) {
  machine->bank[0] = VMACHINE_W1_DEFAULT;
  machine->bank[1] = VMACHINE_W2_DEFAULT;
  vmachine_remap(machine);
  cpu_reset(&machine->c);
}

/* Clean up the virtual machine instance. */
void cleanup_vmachine(vmachine_t *machine) {
  /* Clean up devices */
  acia_destroy(machine->acia1);
  acia_destroy(machine->acia2);
  via_destroy(machine->via);
  fileio_destroy(machine->fio);

  clear_address_range_list(&machine->protected_ranges);

  free(machine->ram);
  free(machine->rom);
  machine->ram = NULL;
  machine->rom = NULL;
}
