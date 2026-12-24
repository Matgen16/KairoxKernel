AS = nasm
HOSTCC ?= gcc
LD=ld
ASFLAGS = -f elf64
LDFLAGS = -n --no-warn-rwx-segments -T linker.ld
CC=gcc
CFLAGS = -ffreestanding -fno-stack-protector -fno-pic -fno-pie -mno-red-zone -Wall -Wextra
GRUB_MKRESCUE=grub-mkrescue
OVMF_VARS_SRC ?= /usr/share/OVMF/OVMF_VARS_4M.fd
GRUB_MKRESCUE_FLAGS = $(if $(GRUB_DIR),-d $(GRUB_DIR))
GRUB_DIR=

all: build/os.iso

build/boot.o: boot/boot.asm
	mkdir -p build
	$(AS) $(ASFLAGS) $< -o $@

build/bootinfo.o: kernel/bootinfo.c kernel/bootinfo.h kernel/multiboot.h
	$(CC) $(CFLAGS) -c $< -o $@

build/font8x16.o: kernel/font8x16.c kernel/font8x16.h
	$(CC) $(CFLAGS) -c $< -o $@

build/kernel.o: kernel/kernel.c kernel/mouse.h kernel/cursor.h kernel/cpuid.h kernel/meminfo.h kernel/pci.h kernel/pmm.h kernel/vmm.h kernel/scheduler.h kernel/blockdev.h kernel/sfs.h kernel/shell.h kernel/tss.h kernel/syscall.h kernel/heap.h kernel/xhci.h kernel/bootinfo.h kernel/e1000.h kernel/net.h
	$(CC) $(CFLAGS) -c $< -o $@

build/tty.o: kernel/tty.c kernel/tty.h kernel/bootinfo.h kernel/screen.h kernel/glyph.h
	$(CC) $(CFLAGS) -c $< -o $@

build/gdt.o: kernel/gdt.c kernel/gdt.h
	$(CC) $(CFLAGS) -c $< -o $@

build/gdt_flush.o: kernel/gdt_flush.asm
	$(AS) $(ASFLAGS) $< -o $@

build/idt.o: kernel/idt.c kernel/idt.h
	$(CC) $(CFLAGS) -c $< -o $@

build/idt_flush.o: kernel/idt_flush.asm
	$(AS) $(ASFLAGS) $< -o $@

build/isr.o: kernel/isr.asm
	$(AS) $(ASFLAGS) $< -o $@

build/kprintf.o: kernel/kprintf.c kernel/kprintf.h
	$(CC) $(CFLAGS) -c $< -o $@

build/pic.o: kernel/pic.c kernel/pic.h
	$(CC) $(CFLAGS) -c $< -o $@

build/keyboard.o: kernel/keyboard.c kernel/keyboard.h kernel/input.h kernel/io.h
	$(CC) $(CFLAGS) -c $< -o $@

build/cpuid.o: kernel/cpuid.c kernel/cpuid.h
	$(CC) $(CFLAGS) -c $< -o $@

build/pci.o: kernel/pci.c kernel/pci.h kernel/io.h
	$(CC) $(CFLAGS) -c $< -o $@

build/meminfo.o: kernel/meminfo.c kernel/meminfo.h kernel/bootinfo.h
	$(CC) $(CFLAGS) -c $< -o $@

build/pmm.o: kernel/pmm.c kernel/pmm.h kernel/bootinfo.h
	$(CC) $(CFLAGS) -c $< -o $@

build/pit.o: kernel/pit.c kernel/pit.h
	$(CC) $(CFLAGS) -c $< -o $@

build/vmm.o: kernel/vmm.c kernel/vmm.h kernel/pmm.h kernel/kprintf.h
	$(CC) $(CFLAGS) -c $< -o $@

build/scheduler.o: kernel/scheduler.c kernel/scheduler.h kernel/pit.h kernel/kprintf.h kernel/vmm.h kernel/tss.h kernel/syscall.h kernel/win.h
	$(CC) $(CFLAGS) -c $< -o $@

build/heap.o: kernel/heap.c kernel/heap.h
	$(CC) $(CFLAGS) -c $< -o $@

build/ata.o: kernel/ata.c kernel/ata.h kernel/io.h
	$(CC) $(CFLAGS) -c $< -o $@

build/blockdev.o: kernel/blockdev.c kernel/blockdev.h kernel/ata.h kernel/xhci.h kernel/pit.h kernel/scheduler.h kernel/heap.h kernel/kprintf.h
	$(CC) $(CFLAGS) -c $< -o $@

build/sfs.o: kernel/sfs.c kernel/sfs.h kernel/blockdev.h kernel/kprintf.h kernel/kstring.h
	$(CC) $(CFLAGS) -c $< -o $@

build/shell.o: kernel/shell.c kernel/edit.h kernel/files.h kernel/mon.h kernel/term.h kernel/wm.h kernel/win.h kernel/point.h kernel/target.h kernel/clip.h kernel/griddemo.h kernel/mouse.h kernel/cursor.h kernel/input.h kernel/shell.h kernel/keyboard.h kernel/tty.h kernel/kprintf.h kernel/kstring.h kernel/sfs.h kernel/pmm.h kernel/scheduler.h kernel/pit.h kernel/ring3_demo.h kernel/loader.h kernel/e1000.h kernel/net.h
	$(CC) $(CFLAGS) -c $< -o $@

build/tss.o: kernel/tss.c kernel/tss.h kernel/gdt.h
	$(CC) $(CFLAGS) -c $< -o $@

build/usermode.o: kernel/usermode.asm
	$(AS) $(ASFLAGS) $< -o $@

build/gfx.o: kernel/gfx.c kernel/gfx.h kernel/bootinfo.h kernel/vmm.h kernel/cursor.h
	$(CC) $(CFLAGS) -c $< -o $@

build/syscall.o: kernel/syscall.c kernel/syscall.h kernel/isr.h kernel/kprintf.h kernel/tty.h kernel/keyboard.h kernel/sfs.h kernel/vmm.h kernel/scheduler.h kernel/win.h kernel/screen.h
	$(CC) $(CFLAGS) -c $< -o $@

build/ring3_demo.o: kernel/ring3_demo.c kernel/ring3_demo.h kernel/vmm.h kernel/tss.h kernel/usermode.h kernel/kprintf.h kernel/syscall.h
	$(CC) $(CFLAGS) -c $< -o $@

build/loader.o: kernel/loader.c kernel/loader.h kernel/sfs.h kernel/vmm.h kernel/usermode.h kernel/kprintf.h
	$(CC) $(CFLAGS) -c $< -o $@

build/xhci.o: kernel/xhci.c kernel/xhci.h kernel/pci.h kernel/vmm.h kernel/heap.h kernel/pit.h kernel/kprintf.h kernel/scheduler.h kernel/keyboard.h
	$(CC) $(CFLAGS) -c $< -o $@

build/e1000.o: kernel/e1000.c kernel/e1000.h kernel/pci.h kernel/vmm.h kernel/io.h kernel/kprintf.h
	$(CC) $(CFLAGS) -c $< -o $@

build/net.o: kernel/net.c kernel/net.h kernel/e1000.h kernel/pit.h kernel/kprintf.h kernel/scheduler.h
	$(CC) $(CFLAGS) -c $< -o $@

NETFLAGS = -netdev user,id=net0 -device e1000,netdev=net0 -object filter-dump,id=netdump,netdev=net0,file=build/net.pcap

build/glyph.o: kernel/glyph.c kernel/glyph.h kernel/font8x16.h
	$(CC) $(CFLAGS) -c $< -o $@

build/screen.o: kernel/screen.c kernel/screen.h kernel/glyph.h kernel/gfx.h kernel/io.h
	$(CC) $(CFLAGS) -c $< -o $@

build/griddemo.o: kernel/griddemo.c kernel/griddemo.h kernel/screen.h kernel/tty.h kernel/keyboard.h kernel/pit.h
	$(CC) $(CFLAGS) -c $< -o $@

build/mouse.o: kernel/mouse.c kernel/mouse.h kernel/input.h kernel/io.h kernel/pic.h kernel/gfx.h kernel/cursor.h
	$(CC) $(CFLAGS) -c $< -o $@

build/cursor.o: kernel/cursor.c kernel/cursor.h kernel/gfx.h kernel/io.h
	$(CC) $(CFLAGS) -c $< -o $@

build/wm.o: kernel/wm.c kernel/wm.h kernel/screen.h kernel/input.h
	$(CC) $(CFLAGS) -c $< -o $@

build/win.o: kernel/win.c kernel/win.h kernel/wm.h kernel/pit.h kernel/screen.h kernel/input.h kernel/keyboard.h kernel/mouse.h kernel/cursor.h kernel/tty.h kernel/heap.h kernel/glyph.h kernel/io.h
	$(CC) $(CFLAGS) -c $< -o $@

build/target.o: kernel/target.c kernel/target.h
	$(CC) $(CFLAGS) -c $< -o $@

build/clip.o: kernel/clip.c kernel/clip.h
	$(CC) $(CFLAGS) -c $< -o $@

build/point.o: kernel/point.c kernel/point.h kernel/target.h kernel/clip.h kernel/win.h kernel/screen.h kernel/cursor.h kernel/mouse.h kernel/keyboard.h kernel/input.h kernel/heap.h kernel/io.h
	$(CC) $(CFLAGS) -c $< -o $@

build/app.o: kernel/app.c kernel/app.h kernel/win.h kernel/pit.h kernel/io.h kernel/scheduler.h kernel/kstring.h
	$(CC) $(CFLAGS) -c $< -o $@

build/edbuf.o: kernel/edbuf.c kernel/edbuf.h
	$(CC) $(CFLAGS) -c $< -o $@

build/edit.o: kernel/edit.c kernel/edit.h kernel/edbuf.h kernel/app.h kernel/files.h kernel/sfs.h kernel/scheduler.h kernel/kstring.h kernel/input.h
	$(CC) $(CFLAGS) -c $< -o $@

build/files.o: kernel/files.c kernel/files.h kernel/app.h kernel/edit.h kernel/shell.h kernel/sfs.h kernel/scheduler.h kernel/kstring.h kernel/input.h kernel/pit.h
	$(CC) $(CFLAGS) -c $< -o $@

build/mon.o: kernel/mon.c kernel/mon.h kernel/app.h kernel/clip.h kernel/scheduler.h kernel/pmm.h kernel/heap.h kernel/net.h kernel/e1000.h kernel/kstring.h kernel/pit.h
	$(CC) $(CFLAGS) -c $< -o $@

build/tscroll.o: kernel/tscroll.c kernel/term.h
	$(CC) $(CFLAGS) -c $< -o $@

build/term.o: kernel/term.c kernel/term.h kernel/app.h kernel/shell.h kernel/target.h kernel/clip.h kernel/tty.h kernel/scheduler.h kernel/kstring.h kernel/input.h
	$(CC) $(CFLAGS) -c $< -o $@

KOBJS = build/boot.o build/bootinfo.o build/font8x16.o build/kernel.o build/tty.o \
        build/gdt.o build/gdt_flush.o \
        build/idt.o build/idt_flush.o build/isr.o build/kprintf.o build/pic.o \
        build/keyboard.o build/cpuid.o build/pci.o build/meminfo.o build/pmm.o \
        build/pit.o build/vmm.o build/scheduler.o build/ata.o build/blockdev.o build/sfs.o build/shell.o \
        build/tss.o build/usermode.o build/syscall.o build/ring3_demo.o build/heap.o \
        build/gfx.o build/mouse.o build/cursor.o build/glyph.o build/screen.o build/griddemo.o build/win.o build/wm.o \
        build/target.o build/clip.o build/point.o \
        build/app.o build/edbuf.o build/edit.o build/files.o build/mon.o build/tscroll.o build/term.o \
        build/xhci.o build/loader.o build/e1000.o build/net.o

build/kernel.elf: $(KOBJS) linker.ld
	$(LD) $(LDFLAGS) $(KOBJS) -o build/kernel.elf

build/os.iso: build/kernel.elf grub.cfg
	mkdir -p build/isodir/boot/grub
	cp build/kernel.elf build/isodir/boot/kernel.elf
	cp grub.cfg build/isodir/boot/grub/grub.cfg
	$(GRUB_MKRESCUE) $(GRUB_MKRESCUE_FLAGS) -o build/os.iso build/isodir

build-iso: build/os.iso
	@echo "build/os.iso is isohybrid and USB-flashable (Etcher/dd)."

build/disk.img:
	mkdir -p build
	qemu-img create -f raw build/disk.img 16M

build/usbdisk.img:
	mkdir -p build
	qemu-img create -f raw build/usbdisk.img 32M

run: build/os.iso build/disk.img build/usbdisk.img
	qemu-system-x86_64 -cdrom build/os.iso -drive file=build/disk.img,format=raw,if=ide,index=0 -no-reboot -no-shutdown -d int,cpu_reset,guest_errors -D build/qemu.log -vga virtio $(NETFLAGS) \
		-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0 \
		-drive file=build/usbdisk.img,if=none,format=raw,id=usbstick -device usb-storage,bus=xhci.0,drive=usbstick

OVMF_CODE ?= /usr/share/OVMF/OVMF_CODE_4M.fd
OVMF_VARS ?= /usr/share/OVMF/OVMF_VARS_4M.fd

run-uefi: build/os.iso build/disk.img build/usbdisk.img
	cp $(OVMF_VARS_SRC) build/OVMF_VARS.fd
	chmod u+w build/OVMF_VARS.fd
	qemu-system-x86_64 -machine pc -m 512 \
		-drive if=pflash,format=raw,unit=0,readonly=on,file=$(OVMF_CODE) \
		-drive if=pflash,format=raw,unit=1,file=build/OVMF_VARS.fd \
		-cdrom build/os.iso \
		-drive file=build/disk.img,format=raw,if=ide,index=0 \
		-no-reboot -no-shutdown -d int,cpu_reset,guest_errors -D build/qemu-uefi.log \
		 -vga virtio $(NETFLAGS)

clean:
	rm -rf build

.PHONY: all clean run run-uefi build-iso

run-curses: build/os.iso build/disk.img build/usbdisk.img
	qemu-system-x86_64 -cdrom build/os.iso -drive file=build/disk.img,format=raw,if=ide,index=0 -no-reboot -no-shutdown -d int,cpu_reset,guest_errors -D build/qemu.log -vga std -display curses $(NETFLAGS) \
		-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0 \
		-drive file=build/usbdisk.img,if=none,format=raw,id=usbstick -device usb-storage,bus=xhci.0,drive=usbstick

.PHONY: run-curses

test-host:
	mkdir -p build
	$(HOSTCC) -g -Wall -Wextra -Ikernel -include tests/host/shim.h -o build/input_test tests/host/input_test.c kernel/keyboard.c kernel/mouse.c kernel/cursor.c
	build/input_test
	$(HOSTCC) -g -Wall -Wextra -Ikernel -include tests/host/shim.h -o build/screen_test tests/host/screen_test.c kernel/screen.c kernel/glyph.c kernel/font8x16.c
	build/screen_test
	$(HOSTCC) -g -Wall -Wextra -Ikernel -include tests/host/shim.h -o build/tty_test tests/host/tty_test.c kernel/tty.c kernel/screen.c kernel/glyph.c kernel/font8x16.c
	build/tty_test
	$(HOSTCC) -g -Wall -Wextra -Ikernel -include tests/host/shim.h -o build/win_test tests/host/win_test.c kernel/win.c kernel/wm.c kernel/screen.c kernel/glyph.c kernel/font8x16.c
	build/win_test
	$(HOSTCC) -g -Wall -Wextra -Ikernel -include tests/host/shim.h -o build/target_test tests/host/target_test.c kernel/target.c
	build/target_test
	$(HOSTCC) -g -Wall -Wextra -Ikernel -include tests/host/shim.h -o build/point_test tests/host/point_test.c kernel/point.c kernel/target.c kernel/clip.c kernel/win.c kernel/wm.c kernel/screen.c kernel/glyph.c kernel/font8x16.c
	build/point_test
	$(HOSTCC) -g -Wall -Wextra -Ikernel -include tests/host/shim.h -o build/wm_test tests/host/wm_test.c kernel/wm.c kernel/screen.c kernel/glyph.c kernel/font8x16.c
	build/wm_test
	$(HOSTCC) -g -Wall -Wextra -Ikernel -o build/edbuf_test tests/host/edbuf_test.c kernel/edbuf.c
	build/edbuf_test
	$(HOSTCC) -g -Wall -Wextra -Ikernel -o build/term_test tests/host/term_test.c kernel/tscroll.c
	build/term_test
	$(HOSTCC) -g -Wall -Wextra -Ikernel -include tests/host/shim.h -o build/apps_test tests/host/apps_test.c kernel/app.c kernel/edit.c kernel/edbuf.c kernel/files.c kernel/mon.c kernel/term.c kernel/tscroll.c kernel/target.c kernel/clip.c kernel/win.c kernel/wm.c kernel/screen.c kernel/glyph.c kernel/font8x16.c
	build/apps_test

test-m6:
	mkdir -p build
	$(HOSTCC) -g -Wall -Wextra -Ikernel -o build/edbuf_test tests/host/edbuf_test.c kernel/edbuf.c
	build/edbuf_test
	$(HOSTCC) -g -Wall -Wextra -Ikernel -o build/term_test tests/host/term_test.c kernel/tscroll.c
	build/term_test
	$(HOSTCC) -g -Wall -Wextra -Ikernel -include tests/host/shim.h -o build/apps_test tests/host/apps_test.c kernel/app.c kernel/edit.c kernel/edbuf.c kernel/files.c kernel/mon.c kernel/term.c kernel/tscroll.c kernel/target.c kernel/clip.c kernel/win.c kernel/wm.c kernel/screen.c kernel/glyph.c kernel/font8x16.c
	build/apps_test

test-m5:
	mkdir -p build
	$(HOSTCC) -g -Wall -Wextra -Ikernel -include tests/host/shim.h -o build/wm_test tests/host/wm_test.c kernel/wm.c kernel/screen.c kernel/glyph.c kernel/font8x16.c
	build/wm_test
	$(HOSTCC) -g -Wall -Wextra -Ikernel -include tests/host/shim.h -o build/win_test tests/host/win_test.c kernel/win.c kernel/wm.c kernel/screen.c kernel/glyph.c kernel/font8x16.c
	build/win_test

.PHONY: test-host test-m5 test-m6

build/winlist.bin: programs/winlist.asm programs/win.inc
	mkdir -p build
	nasm -f bin -I programs/ $< -o $@

build/wintwo.bin: programs/wintwo.asm programs/win.inc
	mkdir -p build
	nasm -f bin -I programs/ $< -o $@

win-demo: build/winlist.bin build/wintwo.bin build/disk.img
	python3 tools/sfsput.py build/disk.img winlist build/winlist.bin
	python3 tools/sfsput.py build/disk.img wintwo build/wintwo.bin

.PHONY: win-demo

test-m4:
	mkdir -p build
	$(HOSTCC) -g -Wall -Wextra -Ikernel -include tests/host/shim.h -o build/target_test tests/host/target_test.c kernel/target.c
	build/target_test
	$(HOSTCC) -g -Wall -Wextra -Ikernel -include tests/host/shim.h -o build/point_test tests/host/point_test.c kernel/point.c kernel/target.c kernel/clip.c kernel/win.c kernel/wm.c kernel/screen.c kernel/glyph.c kernel/font8x16.c
	build/point_test

M4DEMO = build/m4demo/targets.txt build/m4demo/notes.txt build/m4demo/build.log
M4DEMO_PUTS = targets.txt=build/m4demo/targets.txt notes.txt=build/m4demo/notes.txt build.log=build/m4demo/build.log
UEFI_EXTRA ?=
UEFI_NO_DEMO ?=

build/m4demo/targets.txt:
	mkdir -p build/m4demo
	printf 'notes.txt is a file\nbuild.log has the errors\nsee http://10.0.2.2/ or ping 10.0.2.15\nport 8080 and 120 bytes\nkernel/win.c:42: error: example\nsrc/ is a directory\n' > $@

build/m4demo/notes.txt:
	mkdir -p build/m4demo
	printf 'hello from notes\n' > $@

build/m4demo/build.log:
	mkdir -p build/m4demo
	printf 'kernel/point.c:100: warning: example\nkernel/target.c:7: error: example\n' > $@

m4-demo: build/disk.img $(M4DEMO)
	python3 tools/sfsput.py build/disk.img targets.txt build/m4demo/targets.txt
	python3 tools/sfsput.py build/disk.img notes.txt build/m4demo/notes.txt
	python3 tools/sfsput.py build/disk.img build.log build/m4demo/build.log

.PHONY: test-m4 m4-demo

GRUB_MKSTANDALONE ?= grub-mkstandalone
GRUB_EFI_DIR ?=
GRUB_EFI_MODULES = part_msdos fat normal search search_fs_file all_video efi_gop efi_uga multiboot2 configfile

build/BOOTX64.EFI: grub-uefi.cfg
	mkdir -p build
	$(GRUB_MKSTANDALONE) -O x86_64-efi $(if $(GRUB_EFI_DIR),-d $(GRUB_EFI_DIR)) --modules="$(GRUB_EFI_MODULES)" -o $@ "boot/grub/grub.cfg=grub-uefi.cfg"

uefi-image: build/kernel.elf build/BOOTX64.EFI $(M4DEMO)
	python3 tools/mkuefi.py --efi build/BOOTX64.EFI --kernel build/kernel.elf --cfg grub-uefi.cfg \
		$(foreach p,$(if $(UEFI_NO_DEMO),,$(M4DEMO_PUTS)) $(UEFI_EXTRA),--put $(p)) \
		-o build/kairox-uefi.img

.PHONY: uefi-image
