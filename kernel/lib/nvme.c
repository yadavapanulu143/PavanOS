/*
 * NVMe structure decoding.  Pure logic so the register layout, the completion
 * phase bit and the identify strings are unit tested on the host.
 */

#include <nvme.h>

#include <kstring.h>
#include <stddef.h>

int nvme_decode_cap(uint64_t cap, struct nvme_cap_info *out)
{
    if (out == NULL)
        return NVME_EINVAL;

    memset(out, 0, sizeof(*out));

    out->max_queue_entries = (uint16_t)(cap & 0xFFFFu);
    out->contiguous_queues = ((cap >> 16) & 1u) != 0;
    out->timeout_units = (uint8_t)((cap >> 24) & 0xFFu);
    out->doorbell_stride = (uint8_t)((cap >> 32) & 0xFu);
    out->mps_min = (uint8_t)((cap >> 48) & 0xFu);
    out->mps_max = (uint8_t)((cap >> 52) & 0xFu);
    out->css_nvm = (cap & (1ull << 37)) != 0;

    return NVME_OK;
}

uint16_t nvme_completion_status(uint32_t dw3)
{
    return (uint16_t)((dw3 >> 1) & 0x7FFFu);
}

bool nvme_completion_phase(uint32_t dw3)
{
    return (dw3 & 1u) != 0;
}

uint32_t nvme_doorbell_offset(uint8_t doorbell_stride, uint16_t queue_id,
                              bool completion)
{
    uint32_t stride = 4u << doorbell_stride;

    return NVME_REG_DBS + (2u * queue_id + (completion ? 1u : 0u)) * stride;
}

/* Identify strings are space padded and not necessarily NUL terminated. */
static void copy_text(char *target, size_t size, const uint8_t *source,
                      size_t source_bytes)
{
    size_t limit = source_bytes < size - 1 ? source_bytes : size - 1;
    size_t length = 0;

    for (size_t i = 0; i < limit && source[i] != '\0'; i++)
        target[length++] = (char)source[i];

    while (length > 0 && target[length - 1] == ' ')
        length--;

    target[length] = '\0';
}

static uint32_t read_u32(const uint8_t *bytes, uint32_t offset)
{
    uint32_t value;

    memcpy(&value, bytes + offset, 4);
    return value;
}

int nvme_parse_identify(const void *data, uint32_t available,
                        struct nvme_identify *out)
{
    if (data == NULL || out == NULL || available < 520u)
        return NVME_EINVAL;

    const uint8_t *bytes = data;

    memset(out, 0, sizeof(*out));
    copy_text(out->serial, sizeof(out->serial), bytes + 4, 20);
    copy_text(out->model, sizeof(out->model), bytes + 24, 40);
    copy_text(out->firmware, sizeof(out->firmware), bytes + 64, 8);
    out->mdts = bytes[77];
    out->namespace_count = read_u32(bytes, 516);

    return NVME_OK;
}

int nvme_parse_namespace(const void *data, uint32_t available,
                         struct nvme_namespace *out)
{
    if (data == NULL || out == NULL || available < 132u)
        return NVME_EINVAL;

    const uint8_t *bytes = data;
    uint64_t size = 0;
    uint64_t capacity = 0;

    memcpy(&size, bytes, 8);
    memcpy(&capacity, bytes + 8, 8);

    out->size = size;
    out->capacity = capacity;
    out->format_index = (uint8_t)(bytes[26] & 0x0Fu);

    uint32_t format_offset = 128u + 4u * out->format_index;
    uint8_t lba_shift = bytes[format_offset + 2];

    /* The LBA format must exist inside the structure and stay in the range
     * the block layer can express. */
    out->lba_size = lba_shift >= 9u && lba_shift <= 12u
                        ? (1u << lba_shift)
                        : 0u;
    out->formatted = size > 0 && out->lba_size >= 512u;

    return NVME_OK;
}

const char *nvme_status_string(int status)
{
    switch (status) {
    case NVME_OK:           return "ok";
    case NVME_EINVAL:       return "invalid argument";
    case NVME_ENODEV:       return "no NVMe controller";
    case NVME_ENOTREADY:    return "controller not ready";
    case NVME_ETIMEOUT:     return "controller timed out";
    case NVME_EIO:          return "controller error";
    case NVME_ENOMEM:       return "out of DMA memory";
    case NVME_ERANGE:       return "request outside the namespace";
    case NVME_EUNSUPPORTED: return "unsupported namespace format";
    default:                return "unknown error";
    }
}

const char *nvme_stage_string(uint8_t stage)
{
    switch (stage) {
    case NVME_STAGE_NONE:      return "not started";
    case NVME_STAGE_BAR:       return "bar mapped";
    case NVME_STAGE_DISABLE:   return "controller disabled";
    case NVME_STAGE_QUEUES:    return "queues allocated";
    case NVME_STAGE_ENABLE:    return "controller enabled";
    case NVME_STAGE_IDENTIFY:  return "identify controller";
    case NVME_STAGE_NAMESPACE: return "identify namespace";
    case NVME_STAGE_IO_QUEUES: return "io queues";
    case NVME_STAGE_READY:     return "ready";
    default:                   return "unknown";
    }
}
