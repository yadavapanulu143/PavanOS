#ifndef PAVANOS_FBCON_H
#define PAVANOS_FBCON_H

#include <bootinfo.h>
#include <stdbool.h>
#include <stdint.h>

/*
 * Linear framebuffer text console.
 *
 * UEFI machines have no VGA text mode: the firmware leaves the display in a
 * graphics mode described by a GOP framebuffer.  The kernel draws its own
 * 8x13 glyphs into that framebuffer, so the CMD-style console works on
 * laptops that never provide 0xB8000 text memory.
 *
 * The framebuffer is mapped uncached through the virtual memory manager and
 * the whole screen is redrawn from the glyph table on every scroll, so no
 * shadow buffer or extra memory is needed.
 */

/* Map and use the framebuffer described by the boot information. */
bool fbcon_init(const struct boot_framebuffer *fb);

bool fbcon_active(void);

void fbcon_clear(void);
void fbcon_putc(char c);

void fbcon_get_size(uint32_t *cols, uint32_t *rows);

#endif
