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
          -Wall -Wextra -Werror -Ikernel/include

LDFLAGS := -m elf_x86_64 -nostdlib -T boot/link.ld --build-id=none

C_SOURCES   := $(shell find kernel -name '*.c' | sort)
ASM_SOURCES := boot/boot.S

OBJS := $(patsubst %.c,$(BUILD)/%.o,$(C_SOURCES)) \
        $(patsubst %.S,$(BUILD)/%.o,$(ASM_SOURCES))

QEMU_COMMON := -m 256M -smp 2 -machine pc -vga std -k en-us -no-reboot

.PHONY: all kernel iso run run-serial run-vnc debug verify clean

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

clean:
	rm -rf $(BUILD)
