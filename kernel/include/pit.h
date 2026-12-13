#ifndef PAVANOS_PIT_H
#define PAVANOS_PIT_H

#include <stdint.h>

/*
 * 8253/8254 programmable interval timer, channel 0.
 *
 * Channel 0 is wired to IRQ0 and is programmed in mode 3 (square wave) at a
 * fixed frequency; the scheduler uses it as its time base. The counter runs at
 * 1.193182 MHz, so the divisor is the base frequency divided by the requested
 * rate and must fit in 16 bits (1.19 MHz down to ~18.2 Hz).
 */

#define PIT_BASE_FREQUENCY 1193182u
#define PIT_MIN_DIVISOR    2u
#define PIT_MAX_DIVISOR    65535u

enum {
    PIT_OK = 0,
    PIT_EINVAL = -1,
};

/* Divisor for a requested frequency, rounded to the nearest integer. */
static inline uint16_t pit_divisor(uint32_t hz)
{
    if (hz == 0)
        return 0;

    uint32_t divisor = (PIT_BASE_FREQUENCY + hz / 2u) / hz;

    if (divisor < PIT_MIN_DIVISOR)
        divisor = PIT_MIN_DIVISOR;

    if (divisor > PIT_MAX_DIVISOR)
        divisor = PIT_MAX_DIVISOR;

    return (uint16_t)divisor;
}

/* Frequency actually produced for a divisor (rounded). */
static inline uint32_t pit_frequency_for(uint16_t divisor)
{
    if (divisor == 0)
        return 0;

    return (PIT_BASE_FREQUENCY + divisor / 2u) / divisor;
}

int pit_init(uint32_t hz);
uint32_t pit_frequency(void);
uint64_t pit_ticks(void);
void pit_tick(void);

#endif
