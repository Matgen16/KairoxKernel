#include <stdint.h>
#include "gdt.h"
#include "idt.h"
#include "tty.h"
#include "kprintf.h"
#include "pic.h"
#include "keyboard.h"
#include "cpuid.h"
#include "meminfo.h"
#include "pci.h"
#include "pit.h"
#include "pmm.h"
#include "vmm.h"
#include "scheduler.h"
#include "blockdev.h"
#include "sfs.h"
#include "shell.h"
#include "tss.h"
#include "syscall.h"
#include "heap.h"
#include "xhci.h"
#include "bootinfo.h"
#include "gfx.h"
#include "e1000.h"
#include "net.h"
#include "mouse.h"
#include "cursor.h"

static void print_mb(uint64_t bytes)
{
    kprintf("%u MB", (unsigned int)(bytes / (1024 * 1024)));
}

static void print_section(const char *title)
{

    tty_set_color(VGA_COLOR_LIGHT_CYAN, VGA_COLOR_BLACK);
    kprintf("== %s ==\n", title);
    tty_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
}

static volatile uint32_t bg_counter = 0;

static void task_background(void)
{
    for (;;) {
        bg_counter++;
        task_yield();
    }
}

static void storage_task(void)
{
    print_section("filesystem");

    if (blk_init() != 0) {
        kprintf("no USB or ATA disk found\n\n");
        task_exit();
    }

    blk_backend_t backend = blk_active_backend();
    uint32_t sectors = blk_sector_count();
    kprintf("Disk:    ");
    print_mb((uint64_t)sectors * BLK_SECTOR_SIZE);
    kprintf(" (%u sectors, %s)\n", (unsigned int)sectors,
            (backend == BLK_BACKEND_USB) ? "USB mass storage" : "ATA");

    if (sfs_mount() != 0) {
        kprintf("no SFS filesystem found, formatting...\n");
        sfs_format(sectors);
    } else {
        kprintf("SFS filesystem mounted.\n");
    }

    const char *greeting = "Hello World\n";
    uint32_t greeting_len = 0;
    while (greeting[greeting_len] != '\0') {
        greeting_len++;
    }

    sfs_file_t f;

    if (sfs_open("hello.txt", &f) != 0) {
        sfs_create("hello.txt");
        sfs_open("hello.txt", &f);
    }

    sfs_write(&f, greeting, greeting_len);

    char readback[64];
    for (int i = 0; i < 64; i++) readback[i] = 0;
    uint32_t got = sfs_read(&f, readback, sizeof(readback) - 1);
    readback[got] = '\0';

    kprintf("Wrote and read back hello.txt (%u bytes):\n", (unsigned int)got);
    kprintf("%s", readback);

    kprintf("Root directory:\n");
    sfs_list();
    kprintf("\n");

    task_exit();
}

#define BOOT_TRAP_STACK_SIZE 8192
static uint8_t boot_trap_stack[BOOT_TRAP_STACK_SIZE] __attribute__((aligned(16)));

void kernel_main(uint32_t info_ptr, uint32_t magic)
{

    bootinfo_init(magic, info_ptr);

    gdt_init();
    tss_init((uint64_t)(uintptr_t)(boot_trap_stack + BOOT_TRAP_STACK_SIZE));
    idt_init();
    gfx_init();
    tty_init();
    pic_remap(0x20, 0x28);

    tty_set_color(VGA_COLOR_LIGHT_GREEN, VGA_COLOR_BLACK);
    tty_print("OK\n\n");
    tty_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);

    print_section("cpu info");

    char vendor[13];
    char brand[49];
    cpu_get_vendor(vendor);
    cpu_get_brand(brand);

    int logical = cpu_logical_count();
    int cores   = cpu_core_count();
    if (cores > logical) {
        cores = logical;
    }
    int threads_per_core = (cores > 0) ? (logical / cores) : logical;

    kprintf("%s\n", vendor);
    if (brand[0] != '\0') {
        kprintf("%s\n", brand);
    }
    kprintf("cores: %d, logical processors: %d (%d thread(s)/core)\n", cores, logical, threads_per_core);

    print_section("mem info");

    meminfo_t mem;
    meminfo_collect(&mem);

    if (mem.total_bytes > 0) {
        kprintf("Total:   ");
        print_mb(mem.total_bytes);
        kprintf("\n");

        kprintf("Free:    ");
        print_mb(mem.free_bytes);
        kprintf("\n\n");
    } else {

        kprintf("no memory map provided by bootloader.\n\n");
    }

    print_section("physical memory manager");

    pmm_init();

    print_section("virtual memory manager");

    vmm_init();

    tty_fb_map();
    gfx_map();
    cursor_init();

    kprintf("Paging: 4KB pages, first 16 MB identity-mapped, CR3 reloaded.\n\n");

    heap_init();

    uint64_t total_frames = pmm_total_frames();
    uint64_t free_frames  = pmm_free_frames();
    uint64_t used_frames  = pmm_used_frames();

    kprintf("Frames:  %u total, %u used, %u free\n",
            (unsigned int)total_frames, (unsigned int)used_frames, (unsigned int)free_frames);
    kprintf("Managed: ");
    print_mb(total_frames * PMM_FRAME_SIZE);
    kprintf(" (");
    print_mb(free_frames * PMM_FRAME_SIZE);
    kprintf(" free)\n\n");

    print_section("gpu info");

    gpu_info_t gpu;
    pci_find_gpu(&gpu);

    if (gpu.found) {
        kprintf("%s\n", gpu.vendor_name);
        kprintf("Device:  %x:%x\n", gpu.vendor_id, gpu.device_id);
    } else {
        kprintf("no display controller found on pci bus\n\n");
    }
    print_section("network");

    if (e1000_init() == 0) {
        net_init();
    }

    print_section("shell");

    pit_init(100);
    keyboard_init();

    if (mouse_init() && cursor_available()) {
        cursor_show();
    }

    scheduler_init();
    task_create(shell_task, "shell");
    task_create(task_background, "bg");

    task_create(xhci_task, "xhci");

    task_create(storage_task, "storage");

    if (e1000_present()) {
        task_create(net_task, "net");
    }

    tty_set_color(VGA_COLOR_LIGHT_GREEN, VGA_COLOR_BLACK);
    kprintf("starting shell\n\n");
    tty_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);

    __asm__ volatile ("sti");

    scheduler_start();
}
