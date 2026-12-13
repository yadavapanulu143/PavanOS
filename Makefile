# PavanOS build system - x86-64 freestanding kernel, Multiboot 1, GRUB ISO.

BUILD        := build
KERNEL_ELF   := $(BUILD)/kernel.elf
ISO          := $(BUILD)/pavanos.iso
ISO_ROOT     := $(BUILD)/iso

CC           ?= gcc
AS           ?= as
LD           ?= ld
QEMU         ?= qemu-system-x86_64
GRUB_MKRESCUE ?= grub-mkrescue
GRUB_FILE    ?= grub-file

CFLAGS := -m64 -std=gnu11 -O2 -g \
          -ffreestanding -fno-pie -fno-pic -fno-stack-protector \
          -fno-asynchronous-unwind-tables -fno-unwind-tables \
          -mno-red-zone -mcmodel=small -mgeneral-regs-only \
          -Wall -Wextra -Werror -Ikernel/include $(EXTRA_CFLAGS)

LDFLAGS := -m elf_x86_64 -nostdlib -T boot/link.ld --build-id=none

C_SOURCES   := $(shell find kernel -name '*.c' | sort)
ASM_SOURCES := $(shell find boot kernel -name '*.S' | sort)

OBJS := $(patsubst %.c,$(BUILD)/%.o,$(C_SOURCES)) \
        $(patsubst %.S,$(BUILD)/%.o,$(ASM_SOURCES))

QEMU_COMMON := -m 256M -smp 2 -machine pc -vga std -k en-us -no-reboot

# Raw IDE image for the persistent file system (16 MiB, PavanFS limit).
DISK_IMG   := $(BUILD)/disk.img
DISK_SIZE  := 16M
DISK_ARGS  := -drive file=$(DISK_IMG),format=raw,if=ide,index=0

HOST_CC     ?= gcc
HOST_CFLAGS := -std=gnu11 -O2 -Wall -Wextra -Werror -Ikernel/include
TEST_BIN    := $(BUILD)/tests

.PHONY: all kernel iso run run-serial run-vnc debug verify verify-keyboard \
        verify-shell verify-disk fault-iso verify-faults test test-host \
        test-qemu disk disk-fresh run-disk clean

all: kernel

kernel: $(KERNEL_ELF)

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: %.S
	@mkdir -p $(dir $@)
	$(AS) --64 $< -o $@

$(KERNEL_ELF): $(OBJS) boot/link.ld
	@mkdir -p $(dir $@)
	$(LD) $(LDFLAGS) -o $@ $(OBJS)
	@$(GRUB_FILE) --is-x86-multiboot $@
	@echo "kernel: $@ (valid Multiboot 1 image)"

iso: $(ISO)

$(ISO): $(KERNEL_ELF) boot/grub.cfg
	@rm -rf $(ISO_ROOT)
	@mkdir -p $(ISO_ROOT)/boot/grub
	@cp $(KERNEL_ELF) $(ISO_ROOT)/boot/kernel.elf
	@cp boot/grub.cfg $(ISO_ROOT)/boot/grub/grub.cfg
	@$(GRUB_MKRESCUE) -o $@ $(ISO_ROOT) 2>/dev/null || $(GRUB_MKRESCUE) -o $@ $(ISO_ROOT)
	@echo "iso: $@"

# Interactive: QEMU window/terminal forwards the PS/2 keyboard to the guest.
run: $(ISO)
	$(QEMU) -cdrom $(ISO) $(QEMU_COMMON) -display curses -serial mon:stdio

# Interactive run with a persistent disk attached.
run-disk: $(ISO) $(DISK_IMG)
	$(QEMU) -cdrom $(ISO) $(DISK_ARGS) $(QEMU_COMMON) -display curses -serial mon:stdio

# Serial console only (headless).
run-serial: $(ISO)
	$(QEMU) -cdrom $(ISO) $(QEMU_COMMON) -display none -serial mon:stdio

# Remote display: connect a VNC client to port 5901 for interactive keyboard.
run-vnc: $(ISO)
	$(QEMU) -cdrom $(ISO) $(QEMU_COMMON) -vnc 0.0.0.0:1 -serial file:$(BUILD)/serial.log

debug: $(ISO)
	$(QEMU) -cdrom $(ISO) $(QEMU_COMMON) -display none -serial mon:stdio -s -S

verify: $(ISO)
	python3 scripts/verify-boot.py $(ISO)

verify-keyboard: $(ISO)
	python3 scripts/verify-keyboard.py $(ISO)

verify-shell: $(ISO)
	python3 scripts/verify-shell.py $(ISO)

# Disk image for the persistent file system: 16 MiB of zeros, formatted by the
# guest with "FORMAT C:" (PavanFS v1 supports at most 32794 sectors).
disk: $(DISK_IMG)

$(DISK_IMG):
	@mkdir -p $(BUILD)
	@if command -v qemu-img >/dev/null 2>&1; then \
		qemu-img create -f raw $@ $(DISK_SIZE) >/dev/null; \
	else \
		truncate -s $(DISK_SIZE) $@; \
	fi
	@echo "disk: $@ ($(DISK_SIZE) raw image)"

disk-fresh:
	rm -f $(DISK_IMG)
	$(MAKE) disk

verify-disk: $(ISO)
	python3 scripts/verify-disk.py $(ISO)

# Fault-injection builds: 3 = breakpoint, 14 = page fault on an unmapped address.
fault-iso:
	$(MAKE) BUILD=$(BUILD)/fault EXTRA_CFLAGS=-DPAVANOS_FAULT_TEST=3 iso
	$(MAKE) BUILD=$(BUILD)/fault-pf EXTRA_CFLAGS=-DPAVANOS_FAULT_TEST=14 iso

verify-faults: fault-iso
	python3 scripts/verify-faults.py $(BUILD)/fault/pavanos.iso $(BUILD)/fault-pf/pavanos.iso

test: test-host test-qemu

HOST_TESTS := $(TEST_BIN)/test_kb_translate $(TEST_BIN)/test_char_queue \
              $(TEST_BIN)/test_shell_parse $(TEST_BIN)/test_path \
              $(TEST_BIN)/test_memfs $(TEST_BIN)/test_block $(TEST_BIN)/test_pfs

test-host: $(HOST_TESTS)
	@for test in $(HOST_TESTS); do echo "== $$test"; $$test || exit 1; done

$(TEST_BIN)/test_kb_translate: tests/host/test_kb_translate.c kernel/drivers/kb_translate.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@

$(TEST_BIN)/test_char_queue: tests/host/test_char_queue.c kernel/lib/char_queue.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@

$(TEST_BIN)/test_shell_parse: tests/host/test_shell_parse.c kernel/lib/shell_parse.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@

$(TEST_BIN)/test_path: tests/host/test_path.c kernel/lib/path.c kernel/lib/ascii.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@

$(TEST_BIN)/test_memfs: tests/host/test_memfs.c kernel/fs/memfs.c kernel/fs/vfs.c \
                        kernel/lib/ascii.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@

$(TEST_BIN)/test_block: tests/host/test_block.c kernel/fs/block.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@

$(TEST_BIN)/test_pfs: tests/host/test_pfs.c kernel/fs/pfs.c kernel/fs/block.c \
                      kernel/fs/vfs.c kernel/lib/ascii.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) $^ -o $@

test-qemu: $(ISO)
	python3 scripts/verify-boot.py $(ISO)
	python3 scripts/verify-keyboard.py $(ISO)
	python3 scripts/verify-shell.py $(ISO)
	python3 scripts/verify-disk.py $(ISO)
	$(MAKE) fault-iso
	python3 scripts/verify-faults.py $(BUILD)/fault/pavanos.iso $(BUILD)/fault-pf/pavanos.iso

clean:
	rm -rf $(BUILD)
