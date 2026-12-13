#include <pit.h>

#include <io.h>
#include <stdint.h>

#define PIT_CHANNEL0 0x40
#define PIT_COMMAND  0x43

/* Channel 0, lobyte/hibyte access, mode 3 (square wave), binary counter. */
#define PIT_MODE_SQUARE 0x36

static uint32_t frequency;
static volatile uint64_t ticks;

int pit_init(uint32_t hz)
{
    uint16_t divisor = pit_divisor(hz);

    if (divisor == 0)
        return PIT_EINVAL;

    outb(PIT_COMMAND, PIT_MODE_SQUARE);
    outb(PIT_CHANNEL0, (uint8_t)(divisor & 0xFFu));
    outb(PIT_CHANNEL0, (uint8_t)(divisor >> 8));

    frequency = pit_frequency_for(divisor);
    ticks = 0;
    return PIT_OK;
}

uint32_t pit_frequency(void)
{
    return frequency;
}

uint64_t pit_ticks(void)
{
    return ticks;
}

void pit_tick(void)
{
    ticks++;
}
