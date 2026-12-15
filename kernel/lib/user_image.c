/*
 * Flat user executable header validation.
 *
 * Everything here is arithmetic on the header, so the host tests can exercise
 * every rejection path without a CPU, a page table or a scheduler.
 */

#include <user_image.h>

#include <stddef.h>
#include <uspace.h>

int user_image_validate(const struct user_image_header *header,
                        uint64_t file_bytes)
{
    if (header == NULL)
        return USER_IMAGE_EMAGIC;

    /* Never touch a header field before proving the bytes are present: a
     * four-byte file that starts with "PEXE" reaches this function. */
    if (file_bytes < sizeof(struct user_image_header))
        return USER_IMAGE_EBOUNDS;

    if (header->magic != USER_IMAGE_MAGIC)
        return USER_IMAGE_EMAGIC;

    if (header->version != USER_IMAGE_VERSION)
        return USER_IMAGE_EVERSION;

    if (header->header_size != sizeof(struct user_image_header))
        return USER_IMAGE_EHEADER;

    if (header->flags != 0 || header->reserved != 0)
        return USER_IMAGE_EHEADER;

    if (header->load_addr != USPACE_BASE)
        return USER_IMAGE_EADDR;

    if (header->text_size == 0 || (header->text_size % USPACE_PAGE_SIZE) != 0)
        return USER_IMAGE_EALIGN;

    if ((header->mem_size % USPACE_PAGE_SIZE) != 0)
        return USER_IMAGE_EALIGN;

    /* Check each field before adding them: a hostile header must not wrap
     * the size limit and make the loader walk a huge, bogus text range. */
    if (header->text_size > USPACE_IMAGE_MAX ||
        header->mem_size > USPACE_IMAGE_MAX ||
        header->text_size > USPACE_IMAGE_MAX - header->mem_size)
        return USER_IMAGE_ESIZE;

    if (header->file_size < header->text_size ||
        header->file_size > header->text_size + header->mem_size)
        return USER_IMAGE_ESIZE;

    if (file_bytes != sizeof(struct user_image_header) + header->file_size)
        return USER_IMAGE_EBOUNDS;

    if (header->entry < header->load_addr ||
        header->entry - header->load_addr >= header->text_size)
        return USER_IMAGE_EADDR;

    return USER_IMAGE_OK;
}

const char *user_image_status_string(int status)
{
    switch (status) {
    case USER_IMAGE_OK:
        return "ok";
    case USER_IMAGE_EMAGIC:
        return "not a PEXE image";
    case USER_IMAGE_EVERSION:
        return "unsupported image version";
    case USER_IMAGE_EHEADER:
        return "malformed image header";
    case USER_IMAGE_EADDR:
        return "image address outside user space";
    case USER_IMAGE_EALIGN:
        return "image sizes are not page aligned";
    case USER_IMAGE_ESIZE:
        return "image is too large";
    case USER_IMAGE_EBOUNDS:
        return "image is truncated";
    default:
        return "unknown image error";
    }
}
