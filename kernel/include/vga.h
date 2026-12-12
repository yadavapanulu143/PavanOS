#ifndef PAVANOS_DRIVERS_VGA_H
#define PAVANOS_DRIVERS_VGA_H

#include <stddef.h>

#define VGA_COLS 80
#define VGA_ROWS 25

/* Colour attributes: foreground | (background << 4) */
#define VGA_COLOR_BLACK      0x0
#define VGA_COLOR_WHITE      0xF
#define VGA_ATTR_DEFAULT     0x07

void vga_init(void);
void vga_clear(void);
void vga_set_color(unsigned char attr);
void vga_putc(char c);
void vga_write(const char *text);

#endif
