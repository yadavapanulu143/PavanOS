#ifndef PAVANOS_CONSOLE_H
#define PAVANOS_CONSOLE_H

#include <bootinfo.h>
#include <stdbool.h>

/*
 * Console fans every character out to the screen and to COM1.
 *
 * The screen is the VGA text buffer on BIOS machines and a linear framebuffer
 * console on UEFI machines, which have no text mode at all.  Serial output is
 * always produced, so every boot is observable with -serial file:....
 */

void console_init(void);
void console_putc(char c);
void console_puts(const char *text);

/* Clear the screen and send the ANSI clear sequence to COM1. */
void console_clear(void);

/*
 * Switch the screen output to the linear framebuffer described by the boot
 * information.  Returns false and keeps VGA text mode when there is no usable
 * framebuffer (every BIOS boot).
 */
bool console_use_framebuffer(const struct boot_framebuffer *fb);

/* Name of the active screen backend: "vga", "framebuffer" or "none". */
const char *console_screen_name(void);

/* Screen geometry in characters, for diagnostics. */
void console_screen_size(unsigned *cols, unsigned *rows);

/* Minimal formatter: %s %c %d %u %x %p %%. */
void kprintf(const char *fmt, ...);

#endif
