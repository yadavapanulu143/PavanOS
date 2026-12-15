/*
 * Host tests: PEXE header validation (kernel/lib/user_image.c).
 *
 * The loader must reject malformed images before it maps anything, so every
 * field is checked here against a valid header and then broken one at a time.
 */

#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include <uspace.h>
#include <user_image.h>

static int failures;
static int checks;

#define CHECK(cond) do { \
        checks++; \
        if (!(cond)) { \
            failures++; \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        } \
    } while (0)

static struct user_image_header valid_header(void)
{
    struct user_image_header header;

    memset(&header, 0, sizeof(header));
    header.magic = USER_IMAGE_MAGIC;
    header.version = USER_IMAGE_VERSION;
    header.header_size = sizeof(header);
    header.load_addr = USPACE_BASE;
    header.text_size = 4096;
    header.file_size = 4096 + 64;
    header.mem_size = 4096;
    header.entry = USPACE_BASE + 0x10;

    return header;
}

static uint64_t file_bytes_for(const struct user_image_header *header)
{
    return sizeof(*header) + header->file_size;
}

int main(void)
{
    /* The header must stay exactly as documented. */
    CHECK(sizeof(struct user_image_header) == 56);
    CHECK(USER_IMAGE_MAGIC == 0x45584550u);
    CHECK(USPACE_BASE == 0x0000008000000000ull);
    CHECK(USPACE_STACK_TOP == USPACE_BASE + 0x200000ull);
    CHECK(USPACE_DATA_ADDR == USPACE_BASE + 0x100000ull);

    struct user_image_header header = valid_header();
    CHECK(user_image_validate(&header, file_bytes_for(&header)) ==
          USER_IMAGE_OK);

    /* Wrong magic. */
    header = valid_header();
    header.magic = 0x12345678;
    CHECK(user_image_validate(&header, file_bytes_for(&header)) ==
          USER_IMAGE_EMAGIC);

    /* Wrong version. */
    header = valid_header();
    header.version = 2;
    CHECK(user_image_validate(&header, file_bytes_for(&header)) ==
          USER_IMAGE_EVERSION);

    /* Wrong header size, or reserved bits set. */
    header = valid_header();
    header.header_size = 32;
    CHECK(user_image_validate(&header, file_bytes_for(&header)) ==
          USER_IMAGE_EHEADER);

    header = valid_header();
    header.flags = 1;
    CHECK(user_image_validate(&header, file_bytes_for(&header)) ==
          USER_IMAGE_EHEADER);

    /* Load address outside user space, or an entry point outside the text. */
    header = valid_header();
    header.load_addr = 0x00100000;
    CHECK(user_image_validate(&header, file_bytes_for(&header)) ==
          USER_IMAGE_EADDR);

    header = valid_header();
    header.entry = USPACE_BASE + 0x200000;
    CHECK(user_image_validate(&header, file_bytes_for(&header)) ==
          USER_IMAGE_EADDR);

    header = valid_header();
    header.entry = USPACE_BASE + 4096;
    CHECK(user_image_validate(&header, file_bytes_for(&header)) ==
          USER_IMAGE_EADDR);

    /* Alignment. */
    header = valid_header();
    header.text_size = 100;
    CHECK(user_image_validate(&header, file_bytes_for(&header)) ==
          USER_IMAGE_EALIGN);

    header = valid_header();
    header.text_size = 0;
    CHECK(user_image_validate(&header, file_bytes_for(&header)) ==
          USER_IMAGE_EALIGN);

    header = valid_header();
    header.mem_size = 1;
    CHECK(user_image_validate(&header, file_bytes_for(&header)) ==
          USER_IMAGE_EALIGN);

    /* Size limits. */
    header = valid_header();
    header.text_size = USPACE_IMAGE_MAX;
    header.mem_size = 4096;
    header.file_size = header.text_size;
    CHECK(user_image_validate(&header, file_bytes_for(&header)) ==
          USER_IMAGE_ESIZE);

    header = valid_header();
    header.file_size = 4096 + 8192;      /* larger than text + mem */
    CHECK(user_image_validate(&header, file_bytes_for(&header)) ==
          USER_IMAGE_ESIZE);

    /* A file_size smaller than the text range would underflow the data
     * length in the loader. */
    header = valid_header();
    header.file_size = 100;
    CHECK(user_image_validate(&header, file_bytes_for(&header)) ==
          USER_IMAGE_ESIZE);

    /* Arithmetic around the size limit must reject, not wrap. */
    header = valid_header();
    header.text_size = (uint64_t)-4096;
    header.mem_size = 4096;
    header.file_size = 0;
    CHECK(user_image_validate(&header, file_bytes_for(&header)) ==
          USER_IMAGE_ESIZE);

    header = valid_header();
    header.mem_size = (uint64_t)-4096;
    CHECK(user_image_validate(&header, file_bytes_for(&header)) ==
          USER_IMAGE_ESIZE);

    /* Truncated payload: fewer bytes present than the header claims. */
    header = valid_header();
    CHECK(user_image_validate(&header, file_bytes_for(&header) - 1) ==
          USER_IMAGE_EBOUNDS);
    CHECK(user_image_validate(&header, sizeof(header)) ==
          USER_IMAGE_EBOUNDS);

    /* A short file must not be read as a complete header. */
    header = valid_header();
    CHECK(user_image_validate(&header, 0) == USER_IMAGE_EBOUNDS);
    CHECK(user_image_validate(&header, sizeof(header) - 1) ==
          USER_IMAGE_EBOUNDS);

    /* NULL and error strings. */
    CHECK(user_image_validate(NULL, 0) == USER_IMAGE_EMAGIC);
    CHECK(user_image_status_string(USER_IMAGE_OK) != NULL);
    CHECK(user_image_status_string(-999) != NULL);

    /* Data-only image (no text) is refused: there is nothing to run. */
    header = valid_header();
    header.text_size = 0;
    header.entry = USPACE_BASE;
    CHECK(user_image_validate(&header, file_bytes_for(&header)) ==
          USER_IMAGE_EALIGN);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
