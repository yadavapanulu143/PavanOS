/* HEAPSTRESS: repeated allocation, release and reallocation in rounds. */

#include <uapp.h>

#define ROUNDS 6
#define BLOCKS 128

static int checks;
static int failures;

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    for (int round = 0; round < ROUNDS; round++) {
        unsigned char *blocks[BLOCKS];
        size_t sizes[BLOCKS];
        int live[BLOCKS];
        int round_failures = 0;

        for (int i = 0; i < BLOCKS; i++) {
            sizes[i] = 64 + (size_t)((i * 97 + round * 31) % 2048);
            blocks[i] = malloc(sizes[i]);
            live[i] = blocks[i] != NULL;

            if (!live[i]) {
                round_failures++;
                continue;
            }

            memset(blocks[i], (unsigned char)((i + round) & 0xFF), sizes[i]);
        }

        for (int i = 0; i < BLOCKS; i++) {
            if (!live[i])
                continue;

            unsigned char pattern = (unsigned char)((i + round) & 0xFF);

            for (size_t j = 0; j < sizes[i]; j++) {
                if (blocks[i][j] != pattern) {
                    round_failures++;
                    break;
                }
            }
        }

        for (int i = 0; i < BLOCKS; i++) {
            if (!live[i])
                continue;

            if ((i % 3) == 0) {
                free(blocks[i]);
                live[i] = 0;
            } else if ((i % 5) == 0) {
                size_t wanted = sizes[i] * 2 + 16;
                unsigned char *grown = realloc(blocks[i], wanted);

                if (grown == NULL) {
                    round_failures++;
                    continue;
                }

                memset(grown + sizes[i], (unsigned char)((i + round) & 0xFF),
                       wanted - sizes[i]);
                blocks[i] = grown;
                sizes[i] = wanted;
            }
        }

        for (int i = 0; i < BLOCKS; i++) {
            if (live[i])
                free(blocks[i]);
        }

        if (round_failures != 0)
            printf("HEAPSTRESS: round %d had %d failures\n", round,
                   round_failures);

        failures += round_failures;
        checks++;
    }

    printf("HEAPSTRESS: %d rounds, %d blocks per round, %d checks, %d failed\n",
           ROUNDS, BLOCKS, checks, failures);
    return failures != 0;
}
