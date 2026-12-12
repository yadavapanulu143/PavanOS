#ifndef PAVANOS_DRIVERS_SERIAL_H
#define PAVANOS_DRIVERS_SERIAL_H

#define SERIAL_COM1_PORT 0x3F8

void serial_init(void);
int  serial_is_present(void);
void serial_putc(char c);
void serial_write(const char *text);

#endif
