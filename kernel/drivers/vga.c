#include <vga.h>

#include <stdint.h>

#define VGA_MEMORY ((volatile uint16_t *)0xB8000)

static size_t cursor_row;
static size_t cursor_col;
static uint8_t current_attr = VGA_ATTR_DEFAULT;

static uint16_t make_entry(char c, uint8_t attr)
{
    return (uint16_t)(((uint16_t)attr << 8) | (uint8_t)c);
}

static void vga_scroll(void)
{
    for (size_t i = 0; i < (VGA_ROWS - 1) * VGA_COLS; i++)
        VGA_MEMORY[i] = VGA_MEMORY[i + VGA_COLS];

    for (size_t i = (VGA_ROWS - 1) * VGA_COLS; i < VGA_ROWS * VGA_COLS; i++)
        VGA_MEMORY[i] = make_entry(' ', current_attr);
}

void vga_clear(void)
{
    for (size_t i = 0; i < VGA_ROWS * VGA_COLS; i++)
        VGA_MEMORY[i] = make_entry(' ', current_attr);

    cursor_row = 0;
    cursor_col = 0;
}

void vga_init(void)
{
    current_attr = VGA_ATTR_DEFAULT;
    vga_clear();
}

void vga_set_color(unsigned char attr)
{
    current_attr = attr;
}

void vga_putc(char c)
{
    switch (c) {
    case '\n':
        cursor_col = 0;
        cursor_row++;
        break;
    case '\r':
        cursor_col = 0;
        break;
    case '\t':
        do {
            vga_putc(' ');
        } while (cursor_col % 8 != 0);
        break;
    case '\b':
        if (cursor_col > 0) {
            cursor_col--;
            VGA_MEMORY[cursor_row * VGA_COLS + cursor_col] = make_entry(' ', current_attr);
        }
        break;
    default:
        VGA_MEMORY[cursor_row * VGA_COLS + cursor_col] = make_entry(c, current_attr);
        cursor_col++;
        if (cursor_col >= VGA_COLS) {
            cursor_col = 0;
            cursor_row++;
        }
        break;
    }

    while (cursor_row >= VGA_ROWS) {
        vga_scroll();
        cursor_row--;
    }
}

void vga_write(const char *text)
{
    while (*text != '\0')
        vga_putc(*text++);
}
