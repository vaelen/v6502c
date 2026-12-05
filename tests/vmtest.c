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

/* CPU callbacks route through the machine under test */
static vmachine_t *g_m = NULL;

static byte _read(address a) {
    return machine_read(g_m, a);
}

static void _write(address a, byte b) {
    machine_write(g_m, a, b);
}

static int setup(vmachine_t *m, byte *rom, size_t size) {
    vmachine_config_t config;
    int result;
    memset(&config, 0, sizeof(config));
    config.rom_data = rom;
    config.rom_size = size;
    result = init_vmachine(m, &config);
    g_m = m;
    m->c.read = _read;
    m->c.write = _write;
    return result;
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
          m.ram[0x78000L] == 0x11 &&
          m.ram[0x7FFFFL] == 0x22,
          "fixed RAM not in physical blocks 30-31");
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

static void test_stray_rom_write_ignored(void) {
    vmachine_t m;
    setup(&m, image, sizeof(image));
    machine_write(&m, 0xD000, 0x99);
    machine_write(&m, 0xFFFE, 0x1B);
    check("stray rom write ignored",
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
    ok = machine_read(&m, 0xC003) == 0xFF &&   /* reserved system register */
         machine_read(&m, 0xC010) == 0xFF &&   /* reserved, below slot 1 */
         machine_read(&m, 0xC060) == 0xFF &&   /* slot 3, empty */
         machine_read(&m, 0xC0FF) == 0xFF &&   /* slot 7, empty */
         machine_read(&m, 0xC100) == 0xFF &&   /* reserved page */
         machine_read(&m, 0xC1FF) == 0xFF &&
         machine_read(&m, 0xC200) == 0xFF &&   /* slot 1 firmware, none */
         machine_read(&m, 0xCFFF) == 0xFF;
    machine_write(&m, 0xC100, 0x12);
    machine_write(&m, 0xCFFF, 0x13);
    ok = ok &&
         machine_read(&m, 0xC100) == 0xFF &&
         machine_read(&m, 0xCFFF) == 0xFF &&
         m.rom[0x0100] == 0xFF &&
         m.rom[0x0FFF] == 0xFF;
    check("unmapped slot space", ok,
          "unmapped slot space not $FF or writes leaked into memory");
    cleanup_vmachine(&m);
}

/* Slot 1 holds two ACIAs: A2 picks one, A3-A4 are ignored. Slot 2 holds the
   VIA and slot 4 the file I/O device, both with A4 ignored. */
static void test_slot_devices(void) {
    vmachine_t m;
    int ok;
    setup(&m, image, sizeof(image));
    machine_write(&m, 0xC022, 0x0B);   /* ACIA #1 command */
    machine_write(&m, 0xC026, 0x09);   /* ACIA #2 command */
    machine_write(&m, 0xC042, 0x5A);   /* VIA DDRB */
    machine_write(&m, 0xC082, 0x03);   /* file I/O filename index */
    ok = machine_read(&m, 0xC022) == 0x0B &&
         machine_read(&m, 0xC02A) == 0x0B &&
         machine_read(&m, 0xC03A) == 0x0B &&
         machine_read(&m, 0xC026) == 0x09 &&
         machine_read(&m, 0xC03E) == 0x09 &&
         machine_read(&m, 0xC042) == 0x5A &&
         machine_read(&m, 0xC052) == 0x5A &&
         machine_read(&m, 0xC082) == 0x03 &&
         machine_read(&m, 0xC092) == 0x03;
    check("slot 1 dual acia, slot 2 via, slot 4 file i/o", ok,
          "ACIAs not at $C020/$C024 with mirrors, VIA not at $C040/$C050, "
          "or file I/O not at $C080/$C090");
    cleanup_vmachine(&m);
}

static void test_blank_flash(void) {
    vmachine_t m;
    setup(&m, image, 0);
    check("blank flash reads $FF",
          machine_read(&m, 0xD000) == 0xFF && machine_read(&m, 0xFFFF) == 0xFF &&
          m.rom[0] == 0xFF && m.rom[VMACHINE_ROM_SIZE - 1] == 0xFF,
          "unprogrammed flash not $FF");
    cleanup_vmachine(&m);
}

static void test_chip_image(void) {
    vmachine_t m;
    static byte chip[VMACHINE_ROM_SIZE];
    long i;
    int ok;
    for (i = 0; i < VMACHINE_ROM_SIZE; i++) {
        chip[i] = (byte)(i * 3 + 5);
    }
    setup(&m, chip, sizeof(chip));
    ok = m.rom[0] == chip[0] && m.rom[0x7FFFFL] == chip[0x7FFFFL] &&
         machine_read(&m, 0xD000) == chip[0x1000];
    cleanup_vmachine(&m);
    setup(&m, chip, 0x4000); /* over 12K: still a chip image at offset 0 */
    ok = ok && m.rom[0] == chip[0] && m.rom[0x3FFF] == chip[0x3FFF] &&
         m.rom[0x4000] == 0xFF;
    check("whole-chip image loads at flash offset 0", ok,
          "image over 12K not loaded at offset 0");
    cleanup_vmachine(&m);
}

/* Flash unlock: ROM 1 in window 1 puts flash $5555 at $9555; ROM 0 in
 * window 2 (the default) puts flash $2AAA at $EAAA. */
static void unlock(vmachine_t *m) {
    machine_write(m, 0xC000, 0x81);
    machine_write(m, 0x9555, 0xAA);
    machine_write(m, 0xEAAA, 0x55);
}

static void flash_program(vmachine_t *m, byte bank, address a, byte b) {
    unlock(m);
    machine_write(m, 0x9555, 0xA0);
    machine_write(m, 0xC000, bank);
    machine_write(m, a, b);
}

static void finish(vmachine_t *m) {
    long i;
    for (i = 0; i < 100000L; i++) {
        machine_tick(m);
    }
}

static void test_flash_program(void) {
    vmachine_t m;
    setup(&m, image, 0);
    flash_program(&m, 0x83, 0x8123, 0x5A);
    finish(&m);
    check("flash byte program",
          m.rom[3 * 0x4000L + 0x123] == 0x5A && machine_read(&m, 0x8123) == 0x5A,
          "byte not programmed into ROM bank 3");
    cleanup_vmachine(&m);
}

static void test_flash_program_clears_bits_only(void) {
    vmachine_t m;
    setup(&m, image, 0);
    flash_program(&m, 0x82, 0x8000, 0x0F);
    finish(&m);
    flash_program(&m, 0x82, 0x8000, 0xF0);
    finish(&m);
    check("flash program only clears bits",
          m.rom[2 * 0x4000L] == 0x00,
          "programming set bits back to 1");
    cleanup_vmachine(&m);
}

static void test_flash_bad_sequence(void) {
    vmachine_t m;
    setup(&m, image, 0);
    machine_write(&m, 0xC000, 0x81);
    machine_write(&m, 0x9555, 0xAA);
    machine_write(&m, 0x9555, 0x55);  /* wrong address: sequence aborts */
    machine_write(&m, 0x9555, 0xA0);
    machine_write(&m, 0x8000, 0x12);
    check("bad flash sequence aborts",
          m.rom[0x4000] == 0xFF && m.rom[0x5555] == 0xFF,
          "broken unlock sequence still programmed");
    cleanup_vmachine(&m);
}

static void test_flash_sector_erase(void) {
    vmachine_t m;
    long i;
    int ok = 1;
    setup(&m, image, 0);
    memset(m.rom + 2 * 0x4000L, 0x00, 0x4000);
    unlock(&m);
    machine_write(&m, 0x9555, 0x80);
    unlock(&m);
    machine_write(&m, 0xC000, 0x82);
    machine_write(&m, 0x9ABC, 0x30);  /* sector $9000-$9FFF of bank 2 */
    finish(&m);
    for (i = 0x1000; i < 0x2000; i++) {
        ok = ok && m.rom[2 * 0x4000L + i] == 0xFF;
    }
    ok = ok && m.rom[2 * 0x4000L + 0x0FFF] == 0x00 &&
         m.rom[2 * 0x4000L + 0x2000] == 0x00;
    check("flash sector erase", ok, "4K sector not erased, or neighbors touched");
    cleanup_vmachine(&m);
}

static void test_flash_chip_erase(void) {
    vmachine_t m;
    setup(&m, image, sizeof(image));
    unlock(&m);
    machine_write(&m, 0x9555, 0x80);
    unlock(&m);
    machine_write(&m, 0x9555, 0x10);
    finish(&m);
    check("flash chip erase",
          m.rom[0x1000] == 0xFF && m.rom[0x3FFE] == 0xFF,
          "chip not erased");
    cleanup_vmachine(&m);
}

static void test_flash_software_id(void) {
    vmachine_t m;
    int ok;
    setup(&m, image, sizeof(image));
    unlock(&m);
    machine_write(&m, 0x9555, 0x90);
    machine_write(&m, 0xC000, 0x80);
    ok = machine_read(&m, 0x8000) == 0xBF && machine_read(&m, 0x8001) == 0xB7;
    machine_write(&m, 0x8000, 0xF0);
    ok = ok && machine_read(&m, 0xD000) == image[0];
    check("flash software id", ok,
          "expected $BF $B7, then array data after $F0");
    cleanup_vmachine(&m);
}

static void test_flash_busy_status(void) {
    vmachine_t m;
    byte r1, r2;
    setup(&m, image, 0);
    flash_program(&m, 0x83, 0x8000, 0x12);
    r1 = machine_read(&m, 0x8000);
    r2 = machine_read(&m, 0x8000);
    finish(&m);
    check("flash busy status toggles DQ6",
          ((r1 ^ r2) & 0x40) && (r1 & 0x80) == (~0x12 & 0x80) &&
          machine_read(&m, 0x8000) == 0x12,
          "no DQ6 toggle / DQ7 complement while busy");
    cleanup_vmachine(&m);
}

static void test_bank_register_defaults(void) {
    vmachine_t m;
    setup(&m, image, sizeof(image));
    check("bank register defaults",
          machine_read(&m, 0xC000) == 0x00 &&
          machine_read(&m, 0xC001) == 0x80 &&
          machine_read(&m, 0xC002) == 0xFF,
          "expected $00 $80, and no bank count at $C002");
    cleanup_vmachine(&m);
}

static void test_window1_ram_bank(void) {
    vmachine_t m;
    setup(&m, image, sizeof(image));
    machine_write(&m, 0xC000, 0x03);
    machine_write(&m, 0x8000, 0x55);
    check("window 1 ram bank",
          m.ram[3 * 0x4000L] == 0x55 && machine_read(&m, 0xC000) == 0x03,
          "window 1 not mapped to RAM bank 3");
    cleanup_vmachine(&m);
}

static void test_window1_rom_bank(void) {
    vmachine_t m;
    int ok;
    setup(&m, image, sizeof(image));
    m.rom[5 * 0x4000L] = 0x66;
    machine_write(&m, 0xC000, 0x85);
    ok = machine_read(&m, 0x8000) == 0x66;
    machine_write(&m, 0x8000, 0x00);
    check("window 1 rom bank",
          ok && m.rom[5 * 0x4000L] == 0x66,
          "ROM bank 5 not visible or not read-only in window 1");
    cleanup_vmachine(&m);
}

static void test_window2_ram_bank(void) {
    vmachine_t m;
    setup(&m, image, sizeof(image));
    machine_write(&m, 0xC001, 0x02);
    machine_write(&m, 0xFFFE, 0x77);
    check("window 2 ram bank",
          m.ram[2 * 0x4000L + 0x3FFE] == 0x77,
          "window 2 not mapped to RAM bank 2");
    cleanup_vmachine(&m);
}

static void test_window_aliasing(void) {
    vmachine_t m;
    setup(&m, image, sizeof(image));
    machine_write(&m, 0xC000, 0x02);
    machine_write(&m, 0xC001, 0x02);
    machine_write(&m, 0x9000, 0x88);
    check("window aliasing",
          machine_read(&m, 0xD000) == 0x88,
          "same bank in both windows does not alias");
    cleanup_vmachine(&m);
}

static void test_ram_bank30_aliases_fixed(void) {
    vmachine_t m;
    setup(&m, image, sizeof(image));
    machine_write(&m, 0xC000, 0x1E);
    machine_write(&m, 0x8000, 0x99);
    check("ram bank 30 aliases fixed ram",
          machine_read(&m, 0x0000) == 0x99,
          "RAM bank 30 is not fixed block 30");
    cleanup_vmachine(&m);
}

static void test_rom_bank31(void) {
    vmachine_t m;
    int ok;
    setup(&m, image, sizeof(image));
    m.rom[31 * 0x4000L] = 0x5A;
    machine_write(&m, 0xC000, 0x9F);
    ok = machine_read(&m, 0x8000) == 0x5A;
    machine_write(&m, 0xC000, 0xFF); /* reserved bits 6-5 ignored */
    ok = ok && machine_read(&m, 0x8000) == 0x5A;
    check("rom bank 31", ok, "$9F/$FF did not select ROM bank 31");
    cleanup_vmachine(&m);
}

static void test_register_full_byte(void) {
    vmachine_t m;
    int ok;
    setup(&m, image, sizeof(image));
    machine_write(&m, 0xC000, 0x63);
    ok = machine_read(&m, 0xC000) == 0x63;
    machine_write(&m, 0x8000, 0x42);
    check("register stores full byte",
          ok && m.ram[3 * 0x4000L] == 0x42,
          "reserved bits lost or bank bits misread");
    cleanup_vmachine(&m);
}

static void test_sys_reg_reserved(void) {
    vmachine_t m;
    setup(&m, image, sizeof(image));
    check("reserved system registers",
          machine_read(&m, 0xC003) == 0xFF && machine_read(&m, 0xC00F) == 0xFF,
          "reserved system registers not $FF");
    cleanup_vmachine(&m);
}

static void test_vmachine_reset_restores(void) {
    vmachine_t m;
    address vector;
    setup(&m, image, sizeof(image));
    machine_write(&m, 0xC000, 0x03);
    machine_write(&m, 0xC001, 0x01);
    vmachine_reset(&m);
    cpu_step(&m.c); /* the CPU fetches the reset vector on its next step */
    vector = (address)(image[0x2FFC] | (image[0x2FFD] << 8));
    check("vmachine_reset restores banks",
          machine_read(&m, 0xC000) == 0x00 &&
          machine_read(&m, 0xC001) == 0x80 &&
          machine_read(&m, 0xD000) == image[0] &&
          m.c.pc == vector,
          "banks not restored before reset vector fetch");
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
    test_stray_rom_write_ignored();
    test_protect_blocks_ram_write();
    test_unmapped_slot_space();
    test_slot_devices();
    test_blank_flash();
    test_chip_image();

    printf("\n--- Bank Register Tests ---\n");
    test_bank_register_defaults();
    test_window1_ram_bank();
    test_window1_rom_bank();
    test_window2_ram_bank();
    test_window_aliasing();
    test_ram_bank30_aliases_fixed();
    test_rom_bank31();
    test_register_full_byte();
    test_sys_reg_reserved();
    test_vmachine_reset_restores();

    printf("\n--- Flash Tests ---\n");
    test_flash_program();
    test_flash_program_clears_bits_only();
    test_flash_bad_sequence();
    test_flash_sector_erase();
    test_flash_chip_erase();
    test_flash_software_id();
    test_flash_busy_status();

    printf("\n============================\n");
    printf("Tests passed: %d\n", tests_passed);
    printf("Tests failed: %d\n", tests_failed);

    return tests_failed > 0 ? 1 : 0;
}
