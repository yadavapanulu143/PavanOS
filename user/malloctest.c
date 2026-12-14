/* MALLOCTEST: basic allocation, alignment, isolation and release. */

#include <uapp.h>

static int checks;
static int failures;

static void check(int condition, const char *name)
{
    checks++;

    if (!condition) {
        failures++;
        printf("MALLOCTEST: FAIL %s\n", name);
    }
}

static int disjoint(const void *left, size_t left_size, const void *right,
                    size_t right_size)
{
    uintptr_t a = (uintptr_t)left;
    uintptr_t b = (uintptr_t)right;

    return a + left_size <= b || b + right_size <= a;
}

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    check(malloc(0) == NULL, "malloc(0) returns NULL");

    unsigned char *one = malloc(1);

    check(one != NULL, "malloc(1)");
    check(((uintptr_t)one % 16u) == 0, "16-byte alignment");
    one[0] = 0xA5;
    check(one[0] == 0xA5, "one byte round trip");
    free(one);

    unsigned char *a = malloc(64);
    unsigned char *b = malloc(128);
    unsigned char *c = malloc(256);

    check(a != NULL && b != NULL && c != NULL, "three blocks");
    check(((uintptr_t)a % 16u) == 0 && ((uintptr_t)b % 16u) == 0 &&
          ((uintptr_t)c % 16u) == 0, "all blocks aligned");
    check(disjoint(a, 64, b, 128) && disjoint(b, 128, c, 256) &&
          disjoint(a, 64, c, 256), "blocks do not overlap");

    memset(a, 0x11, 64);
    memset(b, 0x22, 128);
    memset(c, 0x33, 256);

    check(a[0] == 0x11 && a[63] == 0x11, "block A intact");
    check(b[0] == 0x22 && b[127] == 0x22, "block B intact");
    check(c[0] == 0x33 && c[255] == 0x33, "block C intact");

    free(b);
    free(a);
    free(c);
    free(NULL);

    check(1, "out-of-order free completes");

    void *many[100];

    for (int i = 0; i < 100; i++) {
        many[i] = malloc((size_t)(i + 1) * 8);
        check(many[i] != NULL, "batch allocation");
    }

    for (int i = 0; i < 100; i++) {
        for (int j = i + 1; j < 100; j++) {
            if (!disjoint(many[i], (size_t)(i + 1) * 8, many[j],
                          (size_t)(j + 1) * 8)) {
                check(0, "batch blocks overlap");
                i = 100;
                break;
            }
        }
    }

    for (int i = 0; i < 100; i++)
        memset(many[i], i & 0xFF, (size_t)(i + 1) * 8);

    for (int i = 0; i < 100; i++)
        check(((unsigned char *)many[i])[0] == (unsigned char)(i & 0xFF),
              "batch pattern");

    for (int i = 0; i < 100; i++)
        free(many[i]);

    unsigned char *aligned = aligned_alloc(64, 100);

    check(aligned != NULL, "aligned_alloc");
    check(((uintptr_t)aligned % 64u) == 0, "aligned_alloc alignment");
    memset(aligned, 0x5A, 100);
    check(aligned[0] == 0x5A && aligned[99] == 0x5A, "aligned contents");
    free(aligned);

    printf("MALLOCTEST: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
