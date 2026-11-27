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
  machine->map[0] = machine->ram + 6 * VMACHINE_BANK_SIZE;
  machine->map[1] = machine->ram + 7 * VMACHINE_BANK_SIZE;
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

/* True for the slot space at $C000-$CFFF. */
static bool is_slot_space(address a) {
  return a >= 0xC000 && a <= 0xCFFF;
}

/* Slot 0 bank control registers: $C000-$C00F. */
static byte bank_read(vmachine_t *machine, byte reg) {
  switch (reg) {
  case 0x00:
  case 0x01:
    return machine->bank[reg];
  case 0x02:
    return (byte)((VMACHINE_ROM_BANKS << 4) | VMACHINE_RAM_BANKS);
  default:
    return 0xFF;
  }
}

static void bank_write(vmachine_t *machine, byte reg, byte b) {
  if (reg == 0x00 || reg == 0x01) {
    machine->bank[reg] = b;
    vmachine_remap(machine);
  }
  /* $C002 is read-only; $C003-$C00F are reserved */
}

byte machine_read(vmachine_t *machine, address a) {
  if (is_slot_space(a)) {
    /* Slot 0, bank control: $C000-$C00F */
    if ((a & 0xFFF0) == 0xC000) {
      return bank_read(machine, (byte)(a & 0x0F));
    }
    /* ACIA #1: $C010-$C013 */
    if (a >= 0xC010 && a <= 0xC013) {
      return acia_read(machine->acia1, (byte)(a & 0x03));
    }
    /* ACIA #2: $C020-$C023 */
    if (a >= 0xC020 && a <= 0xC023) {
      return acia_read(machine->acia2, (byte)(a & 0x03));
    }
    /* VIA: $C030-$C03F */
    if (a >= 0xC030 && a <= 0xC03F) {
      return via_read(machine->via, (byte)(a & 0x0F));
    }
    /* File I/O: $C040-$C04F */
    if (a >= 0xC040 && a <= 0xC04F) {
      return fileio_read(machine->fio, (byte)(a & 0x0F));
    }
    /* Nothing decodes this address */
    return 0xFF;
  }
  return machine->map[a >> 14][a & 0x3FFF];
}

void machine_write(vmachine_t *machine, address a, byte b) {
  if (is_slot_space(a)) {
    /* Slot 0, bank control: $C000-$C00F */
    if ((a & 0xFFF0) == 0xC000) {
      bank_write(machine, (byte)(a & 0x0F), b);
    }
    /* ACIA #1: $C010-$C013 */
    else if (a >= 0xC010 && a <= 0xC013) {
      acia_write(machine->acia1, (byte)(a & 0x03), b);
    }
    /* ACIA #2: $C020-$C023 */
    else if (a >= 0xC020 && a <= 0xC023) {
      acia_write(machine->acia2, (byte)(a & 0x03), b);
    }
    /* VIA: $C030-$C03F */
    else if (a >= 0xC030 && a <= 0xC03F) {
      via_write(machine->via, (byte)(a & 0x0F), b);
    }
    /* File I/O: $C040-$C04F */
    else if (a >= 0xC040 && a <= 0xC04F) {
      fileio_write(machine->fio, (byte)(a & 0x0F), b);
    }
    /* Writes nothing decodes are ignored */
    return;
  }
  if (machine->map_rom[a >> 14]) {
    if (V6502C_VERBOSE) {
      fprintf(stderr, "Write to ROM address %04X ignored\n", a);
    }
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

  /* Load the ROM image into ROM bank 0, where window 2 shows it at $D000 */
  image_size = config->rom_size;
  if (image_size > VMACHINE_ROM_IMAGE_SIZE) {
    image_size = VMACHINE_ROM_IMAGE_SIZE;
  }
  if (config->rom_data != NULL && image_size > 0) {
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
