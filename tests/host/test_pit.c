/* Host tests for the PIT divisor arithmetic (kernel/include/pit.h). */

#include <pit.h>

#include <stdio.h>

static int checks;
static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        checks++;                                                              \
        if (!(cond)) {                                                         \
            failures++;                                                        \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
        }                                                                      \
    } while (0)

int main(void)
{
    /* The scheduler time base: 100 Hz must come back exactly. */
    CHECK(pit_divisor(100) == 11932);
    CHECK(pit_frequency_for(pit_divisor(100)) == 100);
    CHECK(pit_frequency_for(pit_divisor(50)) == 50);
    CHECK(pit_frequency_for(pit_divisor(1000)) == 1000);

    /* Out of range requests are clamped to the counter limits. */
    CHECK(pit_divisor(0) == 0);
    CHECK(pit_divisor(1193182) == PIT_MIN_DIVISOR);
    CHECK(pit_divisor(4000000) == PIT_MIN_DIVISOR);
    CHECK(pit_divisor(10) == PIT_MAX_DIVISOR);
    CHECK(pit_divisor(18) == PIT_MAX_DIVISOR);
    CHECK(pit_divisor(19) == 62799);

    /* The reported frequency stays within 1% of the request. */
    for (uint32_t hz = 20; hz <= 20000; hz += 37) {
        uint32_t actual = pit_frequency_for(pit_divisor(hz));

        CHECK(actual + actual / 100 >= hz);
        CHECK(actual <= hz + hz / 100 + 1);
    }

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
