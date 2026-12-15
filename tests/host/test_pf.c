/* Host tests for page-fault error decoding (kernel/lib/pf.c). */

#include <pf.h>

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
    struct pf_info info = pf_decode(0);
    CHECK(!info.present && !info.write && !info.user);
    CHECK(!info.reserved && !info.instruction && !info.protection_key);
    CHECK(!info.shadow_stack && !info.sgx && info.unknown == 0);
    CHECK(pf_kind_string(&info) != NULL);
    CHECK(pf_access_string(&info) != NULL);
    CHECK(pf_access_string(&info)[0] == 'r');

    info = pf_decode(PF_ERROR_PRESENT | PF_ERROR_WRITE | PF_ERROR_USER);
    CHECK(info.present && info.write && info.user);
    CHECK(!info.instruction && info.unknown == 0);
    CHECK(pf_kind_string(&info)[0] == 'p');
    CHECK(pf_access_string(&info)[0] == 'w');

    info = pf_decode(PF_ERROR_USER | PF_ERROR_INSTRUCTION);
    CHECK(!info.present && info.user && info.instruction);
    CHECK(pf_kind_string(&info)[0] == 'n');
    CHECK(pf_access_string(&info)[0] == 'i');

    info = pf_decode(PF_ERROR_RESERVED | PF_ERROR_PROTECTION |
                     PF_ERROR_SHADOW_STACK | PF_ERROR_SGX | 0x1000);
    CHECK(info.reserved && info.protection_key);
    CHECK(info.shadow_stack && info.sgx);
    CHECK(info.unknown == 0x1000);
    CHECK(!info.present && !info.write && !info.user);

    CHECK(pf_kind_string(NULL) != NULL);
    CHECK(pf_access_string(NULL) != NULL);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
