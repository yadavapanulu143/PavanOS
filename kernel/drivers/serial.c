#include <serial.h>

#include <io.h>
#include <stdint.h>

#define COM1 ((uint16_t)SERIAL_COM1_PORT)

#define UART_DATA        0
#define UART_INT_ENABLE  1
#define UART_FIFO_CTRL   2
#define UART_LINE_CTRL   3
#define UART_MODEM_CTRL  4
#define UART_LINE_STATUS 5

#define LSR_TX_EMPTY 0x20

static int present;

void serial_init(void)
{
    outb(COM1 + UART_INT_ENABLE, 0x00);   /* disable UART interrupts      */
    outb(COM1 + UART_LINE_CTRL, 0x80);    /* enable DLAB                  */
    outb(COM1 + UART_DATA, 0x01);         /* divisor 1 -> 115200 baud     */
    outb(COM1 + UART_INT_ENABLE, 0x00);
    outb(COM1 + UART_LINE_CTRL, 0x03);    /* 8 bits, no parity, 1 stop    */
    outb(COM1 + UART_FIFO_CTRL, 0xC7);    /* enable and clear FIFOs       */
    outb(COM1 + UART_MODEM_CTRL, 0x0B);   /* DTR, RTS, OUT2               */

    /* Loopback probe: a missing UART reads back 0xFF. */
    outb(COM1 + UART_MODEM_CTRL, 0x1E);
    outb(COM1 + UART_DATA, 0xAE);
    present = (inb(COM1 + UART_DATA) == 0xAE);
    outb(COM1 + UART_MODEM_CTRL, 0x0B);
}

int serial_is_present(void)
{
    return present;
}

void serial_putc(char c)
{
    if (!present)
        return;

    if (c == '\n')
        serial_putc('\r');

    while ((inb(COM1 + UART_LINE_STATUS) & LSR_TX_EMPTY) == 0)
        ;

    outb(COM1 + UART_DATA, (uint8_t)c);
}

void serial_write(const char *text)
{
    while (*text != '\0')
        serial_putc(*text++);
}
