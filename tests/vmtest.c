/**
 * vMachine memory map and bank switching tests.
 *
 * Copyright (c) 2025 Andrew C. Young
 *
 * MIT License - see LICENSE file for details.
 */

#include <stdio.h>
#include <string.h>
#include "vmachine.h"

/* ANSI color codes for terminal output */
#define COLOR_GREEN "\033[32m"
#define COLOR_RED "\033[31m"
#define COLOR_RESET "\033[0m"

/* Test result tracking */
static int tests_passed = 0;
static int tests_failed = 0;

/* 12K ROM image: byte i is (i * 7 + 1) */
static byte image[VMACHINE_ROM_IMAGE_SIZE];

static void pass(const char *test_name) {
    printf("Testing %s... " COLOR_GREEN "passed" COLOR_RESET "\n", test_name);
    tests_passed++;
}

static void fail(const char *test_name, const char *reason) {
    printf("Testing %s... " COLOR_RED "failed" COLOR_RESET ": %s\n", test_name, reason);
    tests_failed++;
}

static void check(const char *test_name, int ok, const char *reason) {
    if (ok) {
        pass(test_name);
    } else {
        fail(test_name, reason);
    }
}

static int setup(vmachine_t *m, byte *rom, size_t size) {
    vmachine_config_t config;
    memset(&config, 0, sizeof(config));
    config.rom_data = rom;
    config.rom_size = size;
    return init_vmachine(m, &config);
}

static void test_rom_image_in_bank0(void) {
    vmachine_t m;
    setup(&m, image, sizeof(image));
    check("rom image in bank 0",
          machine_read(&m, 0xD000) == image[0] &&
          machine_read(&m, 0xFFFC) == image[0x2FFC] &&
          m.rom[0x1000] == image[0],
          "image not at $D000 / rom offset $1000");
    cleanup_vmachine(&m);
}

static void test_fixed_ram_rw(void) {
    vmachine_t m;
    setup(&m, image, sizeof(image));
    machine_write(&m, 0x0000, 0x11);
    machine_write(&m, 0x7FFF, 0x22);
    check("fixed ram read/write",
          machine_read(&m, 0x0000) == 0x11 &&
          machine_read(&m, 0x7FFF) == 0x22 &&
          m.ram[0x18000L] == 0x11 &&
          m.ram[0x1FFFFL] == 0x22,
          "fixed RAM not in physical blocks 6-7");
    cleanup_vmachine(&m);
}

static void test_window1_default_ram_bank0(void) {
    vmachine_t m;
    setup(&m, image, sizeof(image));
    machine_write(&m, 0x8000, 0x33);
    machine_write(&m, 0xBFFF, 0x34);
    check("window 1 defaults to ram bank 0",
          m.ram[0] == 0x33 && m.ram[0x3FFF] == 0x34,
          "window 1 not mapped to RAM block 0");
    cleanup_vmachine(&m);
}

static void test_rom_bank_read_only(void) {
    vmachine_t m;
    setup(&m, image, sizeof(image));
    machine_write(&m, 0xD000, 0x99);
    machine_write(&m, 0xFFFE, 0x1B);
    check("rom bank is read-only",
          m.rom[0x1000] == image[0] &&
          m.rom[0x3FFE] == image[0x2FFE] &&
          machine_read(&m, 0xFFFE) == image[0x2FFE],
          "write to ROM changed it");
    cleanup_vmachine(&m);
}

static void test_protect_blocks_ram_write(void) {
    vmachine_t m;
    address_range ar;
    setup(&m, image, sizeof(image));
    ar.start = 0x0200;
    ar.end = 0x02FF;
    add_protected_range(&m, ar);
    machine_write(&m, 0x0200, 0x5A);
    check("protect blocks ram write",
          machine_read(&m, 0x0200) == 0,
          "write to protected RAM went through");
    cleanup_vmachine(&m);
}

static void test_unmapped_slot_space(void) {
    vmachine_t m;
    int ok;
    setup(&m, image, sizeof(image));
    ok = machine_read(&m, 0xC003) == 0xFF &&
         machine_read(&m, 0xC014) == 0xFF &&
         machine_read(&m, 0xC050) == 0xFF &&
         machine_read(&m, 0xC100) == 0xFF &&
         machine_read(&m, 0xCFFF) == 0xFF;
    machine_write(&m, 0xC100, 0x12);
    machine_write(&m, 0xCFFF, 0x13);
    ok = ok &&
         machine_read(&m, 0xC100) == 0xFF &&
         machine_read(&m, 0xCFFF) == 0xFF &&
         m.rom[0x0100] == 0 &&
         m.rom[0x0FFF] == 0;
    check("unmapped slot space", ok,
          "unmapped slot space not $FF or writes leaked into memory");
    cleanup_vmachine(&m);
}

static void test_empty_rom_image(void) {
    vmachine_t m;
    setup(&m, image, 0);
    check("empty rom image",
          machine_read(&m, 0xD000) == 0 && machine_read(&m, 0xFFFF) == 0,
          "ROM not zeroed");
    cleanup_vmachine(&m);
}

int main(void) {
    long i;
    for (i = 0; i < (long)sizeof(image); i++) {
        image[i] = (byte)(i * 7 + 1);
    }

    printf("--- Memory Map Tests ---\n");
    test_rom_image_in_bank0();
    test_fixed_ram_rw();
    test_window1_default_ram_bank0();
    test_rom_bank_read_only();
    test_protect_blocks_ram_write();
    test_unmapped_slot_space();
    test_empty_rom_image();

    printf("\n============================\n");
    printf("Tests passed: %d\n", tests_passed);
    printf("Tests failed: %d\n", tests_failed);

    return tests_failed > 0 ? 1 : 0;
}
