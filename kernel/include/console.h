#ifndef PAVANOS_CONSOLE_H
#define PAVANOS_CONSOLE_H

/* Console fans every character out to the VGA text screen and to COM1. */

void console_init(void);
void console_putc(char c);
void console_puts(const char *text);

/* Clear the VGA screen and send the ANSI clear sequence to COM1. */
void console_clear(void);

/* Minimal formatter: %s %c %d %u %x %p %%. */
void kprintf(const char *fmt, ...);

#endif
