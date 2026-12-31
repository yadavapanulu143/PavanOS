/* Host tests for the NVMe structure decoding (kernel/lib/nvme.c). */

#include <nvme.h>

#include <stdio.h>
#include <string.h>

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

static void put_u32(uint8_t *bytes, uint32_t offset, uint32_t value)
{
    memcpy(bytes + offset, &value, 4);
}

static void put_u64(uint8_t *bytes, uint32_t offset, uint64_t value)
{
    memcpy(bytes + offset, &value, 8);
}

static void test_cap(void)
{
    struct nvme_cap_info cap;
    uint64_t value = 0;

    value |= 0x7FFull;                 /* MQES */
    value |= 1ull << 16;               /* CQR */
    value |= 0xF0ull << 24;            /* TO */
    value |= 2ull << 32;               /* DSTRD */
    value |= 1ull << 48;               /* MPSMIN */
    value |= 4ull << 52;               /* MPSMAX */
    value |= 1ull << 37;               /* CSS.NVM */

    CHECK(nvme_decode_cap(value, &cap) == NVME_OK);
    CHECK(cap.max_queue_entries == 0x7FF);
    CHECK(cap.contiguous_queues);
    CHECK(cap.timeout_units == 0xF0);
    CHECK(cap.doorbell_stride == 2);
    CHECK(cap.mps_min == 1);
    CHECK(cap.mps_max == 4);
    CHECK(cap.css_nvm);

    CHECK(nvme_decode_cap(value, NULL) == NVME_EINVAL);

    memset(&cap, 0xFF, sizeof(cap));
    CHECK(nvme_decode_cap(0, &cap) == NVME_OK);
    CHECK(!cap.css_nvm);
    CHECK(cap.max_queue_entries == 0);
}

static void test_completion(void)
{
    /* Phase bit 0, status in bits 1..15. */
    CHECK(nvme_completion_phase(1u));
    CHECK(!nvme_completion_phase(0u));
    CHECK(nvme_completion_status(0u) == 0);
    CHECK(nvme_completion_status(1u) == 0);
    CHECK(nvme_completion_status(3u) == 1);
    CHECK(nvme_completion_status((0x7FFFu << 1) | 1u) == 0x7FFF);
}

static void test_doorbell(void)
{
    CHECK(nvme_doorbell_offset(0, 0, false) == 0x1000);
    CHECK(nvme_doorbell_offset(0, 0, true) == 0x1004);
    CHECK(nvme_doorbell_offset(0, 1, false) == 0x1008);
    CHECK(nvme_doorbell_offset(0, 1, true) == 0x100C);
    /* DSTRD 2 means 16-byte strides. */
    CHECK(nvme_doorbell_offset(2, 0, false) == 0x1000);
    CHECK(nvme_doorbell_offset(2, 0, true) == 0x1010);
    CHECK(nvme_doorbell_offset(2, 1, false) == 0x1020);
}

static void test_identify(void)
{
    uint8_t data[4096];
    struct nvme_identify identity;

    memset(data, 0, sizeof(data));
    memcpy(data + 4, "S3KPNX0M123456     ", 20);
    memcpy(data + 24, "QEMU NVMe Ctrl                          ", 40);
    memcpy(data + 64, "1.0     ", 8);
    data[77] = 5;
    put_u32(data, 516, 1);

    CHECK(nvme_parse_identify(data, sizeof(data), &identity) == NVME_OK);
    CHECK(strcmp(identity.serial, "S3KPNX0M123456") == 0);
    CHECK(strcmp(identity.model, "QEMU NVMe Ctrl") == 0);
    CHECK(strcmp(identity.firmware, "1.0") == 0);
    CHECK(identity.mdts == 5);
    CHECK(identity.namespace_count == 1);

    CHECK(nvme_parse_identify(data, 100, &identity) == NVME_EINVAL);
    CHECK(nvme_parse_identify(NULL, sizeof(data), &identity) == NVME_EINVAL);

    /* A model name that fills the field must be truncated, not overrun. */
    memset(data + 24, 'M', 40);
    CHECK(nvme_parse_identify(data, sizeof(data), &identity) == NVME_OK);
    CHECK(strlen(identity.model) == 40);
}

static void test_namespace(void)
{
    uint8_t data[4096];
    struct nvme_namespace ns;

    memset(data, 0, sizeof(data));
    put_u64(data, 0, 0x2000000ull);    /* NSZE */
    put_u64(data, 8, 0x2000000ull);    /* NCAP */
    data[26] = 0;                      /* FLBAS: format 0 */
    data[128 + 2] = 9;                 /* LBAF 0: 2^9 = 512 bytes */

    CHECK(nvme_parse_namespace(data, sizeof(data), &ns) == NVME_OK);
    CHECK(ns.size == 0x2000000ull);
    CHECK(ns.lba_size == 512);
    CHECK(ns.format_index == 0);
    CHECK(ns.formatted);

    /* Format 1 with 4096-byte blocks. */
    data[26] = 1;
    data[128 + 4 + 2] = 12;

    CHECK(nvme_parse_namespace(data, sizeof(data), &ns) == NVME_OK);
    CHECK(ns.lba_size == 4096);
    CHECK(ns.format_index == 1);

    /* A format index outside the structure is not usable. */
    data[26] = 0x0F;
    CHECK(nvme_parse_namespace(data, sizeof(data), &ns) == NVME_OK);
    CHECK(ns.lba_size == 0);
    CHECK(!ns.formatted);

    /* An unformatted namespace reports zero blocks. */
    put_u64(data, 0, 0);
    data[26] = 0;
    CHECK(nvme_parse_namespace(data, sizeof(data), &ns) == NVME_OK);
    CHECK(!ns.formatted);

    CHECK(nvme_parse_namespace(data, 64, &ns) == NVME_EINVAL);
    CHECK(nvme_parse_namespace(data, sizeof(data), NULL) == NVME_EINVAL);
}

static void test_status_strings(void)
{
    CHECK(strcmp(nvme_status_string(NVME_OK), "ok") == 0);
    CHECK(strcmp(nvme_status_string(NVME_ETIMEOUT),
                 "controller timed out") == 0);
    CHECK(strcmp(nvme_status_string(-999), "unknown error") == 0);

    CHECK(strcmp(nvme_stage_string(NVME_STAGE_NONE), "not started") == 0);
    CHECK(strcmp(nvme_stage_string(NVME_STAGE_READY), "ready") == 0);
    CHECK(strcmp(nvme_stage_string(200), "unknown") == 0);
}

int main(void)
{
    test_cap();
    test_completion();
    test_doorbell();
    test_identify();
    test_namespace();
    test_status_strings();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
