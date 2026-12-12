#ifndef PAVANOS_KEYBOARD_H
#define PAVANOS_KEYBOARD_H

#include <stdbool.h>
#include <stddef.h>

/* Initialise the PS/2 controller side and unmask IRQ1. */
void keyboard_init(void);

/* IRQ1 handler: read one scancode and queue the resulting character. */
void keyboard_handler(void);

/* Consumer API used by the shell. */
bool keyboard_has_input(void);
int keyboard_read_char(void);                 /* -1 when empty */
size_t keyboard_read(char *dst, size_t max);  /* returns chars copied */
void keyboard_clear(void);

#endif
