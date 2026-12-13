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

/* Console ownership: a user process that reads the keyboard takes the console
 * away from the shell until it exits, so keystrokes are not split between
 * two readers. */
size_t keyboard_read_for(int pid, char *dst, size_t max);
void keyboard_release_reader(int pid);
void keyboard_reset_reader(void);
int keyboard_console_owner(void);
void keyboard_clear(void);

#endif
