#include <fbcon.h>

#include <font.h>
#include <string.h>
#include <vmm.h>

#define FBCON_MAX_COLS 320
#define FBCON_MAX_ROWS 120
#define FBCON_TARGET_COLS 120

static struct {
    volatile uint8_t *base; /* mapped framebuffer */
    uint32_t width;
    uint32_t height;
    uint32_t pitch; /* bytes per scan line */
    uint32_t bpp;
    uint32_t bytes_per_pixel;
    uint32_t scale; /* pixels per font pixel */
    uint32_t cols;
    uint32_t rows;
    uint32_t col;
    uint32_t row;
    uint32_t fg;
    uint32_t bg;
    bool ready;
} fb;

static uint32_t pack(uint8_t r, uint8_t g, uint8_t b)
{
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static uint32_t to_pixel(uint32_t rgb)
{
    uint8_t r = (rgb >> 16) & 0xFF;
    uint8_t g = (rgb >> 8) & 0xFF;
    uint8_t b = rgb & 0xFF;

    switch (fb.bpp) {
    case 32:
        return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
    case 24:
        return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
    case 16:
        return (uint32_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    case 15:
        return (uint32_t)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
    default:
        return (r + g + b) / 3u > 127u ? 0xFFFFFFu : 0u;
    }
}

static void store(uint32_t x, uint32_t y, uint32_t pixel)
{
    uint8_t *dst = (uint8_t *)fb.base + (uint64_t)y * fb.pitch +
                   (uint64_t)x * fb.bytes_per_pixel;

    if (fb.bytes_per_pixel == 4) {
        *(volatile uint32_t *)dst = pixel;
    } else if (fb.bytes_per_pixel == 3) {
        dst[0] = (uint8_t)(pixel & 0xFF);
        dst[1] = (uint8_t)((pixel >> 8) & 0xFF);
        dst[2] = (uint8_t)((pixel >> 16) & 0xFF);
    } else {
        *(volatile uint16_t *)dst = (uint16_t)pixel;
    }
}

static void fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t pixel)
{
    for (uint32_t row = 0; row < h; row++)
        for (uint32_t col = 0; col < w; col++)
            store(x + col, y + row, pixel);
}

static void draw_cell(uint32_t col, uint32_t row, unsigned char code, bool cursor)
{
    uint32_t cell_w = FONT_GLYPH_WIDTH * fb.scale;
    uint32_t cell_h = FONT_GLYPH_HEIGHT * fb.scale;
    uint32_t x = col * cell_w;
    uint32_t y = row * cell_h;

    fill(x, y, cell_w, cell_h, fb.bg);

    for (uint32_t line = 0; line < FONT_GLYPH_HEIGHT; line++) {
        uint8_t bits = font8x13_glyphs[code][line];

        if (bits == 0)
            continue;

        for (uint32_t bit = 0; bit < FONT_GLYPH_WIDTH; bit++) {
            if ((bits & (0x80u >> bit)) == 0)
                continue;

            fill(x + bit * fb.scale, y + line * fb.scale, fb.scale, fb.scale,
                 fb.fg);
        }
    }

    if (cursor) {
        uint32_t underline = cell_h > 3 ? 2 : 1;

        fill(x, y + cell_h - underline, cell_w, underline, fb.fg);
    }
}

static void scroll(void)
{
    uint32_t cell_h = FONT_GLYPH_HEIGHT * fb.scale;
    uint32_t used = fb.rows * cell_h;
    uint32_t row_bytes = (uint32_t)((uint64_t)fb.width * fb.bytes_per_pixel);

    memmove((void *)fb.base, (void *)(fb.base + (uint64_t)cell_h * fb.pitch),
            (size_t)((uint64_t)(used - cell_h) * fb.pitch));

    for (uint32_t y = used - cell_h; y < used; y++)
        for (uint32_t x = 0; x < row_bytes / fb.bytes_per_pixel; x++)
            store(x, y, fb.bg);
}

bool fbcon_init(const struct boot_framebuffer *info)
{
    if (info == NULL || info->address == 0 || info->width < 320 ||
        info->height < 200 || info->pitch < info->width)
        return false;

    if (info->bpp != 15 && info->bpp != 16 && info->bpp != 24 &&
        info->bpp != 32)
        return false;

    uint64_t size = (uint64_t)info->pitch * info->height;
    void *virt = NULL;

    if (vmm_map_mmio(info->address, size, &virt) != VMM_OK)
        return false;

    fb.base = (volatile uint8_t *)virt;
    fb.width = info->width;
    fb.height = info->height;
    fb.pitch = info->pitch;
    fb.bpp = info->bpp;
    fb.bytes_per_pixel = info->bpp / 8;

    uint32_t scale = info->width / (FONT_GLYPH_WIDTH * FBCON_TARGET_COLS);

    if (scale < 1)
        scale = 1;

    fb.scale = scale;
    fb.cols = info->width / (FONT_GLYPH_WIDTH * scale);
    fb.rows = info->height / (FONT_GLYPH_HEIGHT * scale);

    if (fb.cols > FBCON_MAX_COLS)
        fb.cols = FBCON_MAX_COLS;

    if (fb.rows > FBCON_MAX_ROWS)
        fb.rows = FBCON_MAX_ROWS;

    fb.fg = to_pixel(pack(0xAA, 0xAA, 0xAA));
    fb.bg = to_pixel(pack(0x00, 0x00, 0x00));
    fb.col = 0;
    fb.row = 0;
    fb.ready = true;

    fbcon_clear();
    return true;
}

bool fbcon_active(void)
{
    return fb.ready;
}

void fbcon_clear(void)
{
    if (!fb.ready)
        return;

    fill(0, 0, fb.width, (uint32_t)((uint64_t)fb.rows * FONT_GLYPH_HEIGHT * fb.scale),
         fb.bg);
    fb.col = 0;
    fb.row = 0;
    draw_cell(0, 0, ' ', true);
}

void fbcon_putc(char c)
{
    if (!fb.ready)
        return;

    draw_cell(fb.col, fb.row, ' ', false);

    if (c == '\n') {
        fb.col = 0;

        if (++fb.row >= fb.rows) {
            scroll();
            fb.row = fb.rows - 1;
        }
    } else if (c == '\r') {
        fb.col = 0;
    } else if (c == '\b') {
        if (fb.col > 0) {
            fb.col--;
            draw_cell(fb.col, fb.row, ' ', false);
        }
    } else if (c == '\t') {
        fb.col = (fb.col + 8) & ~7u;

        if (fb.col >= fb.cols) {
            fb.col = 0;

            if (++fb.row >= fb.rows) {
                scroll();
                fb.row = fb.rows - 1;
            }
        }
    } else if ((unsigned char)c >= 0x20) {
        draw_cell(fb.col, fb.row, (unsigned char)c, false);

        if (++fb.col >= fb.cols) {
            fb.col = 0;

            if (++fb.row >= fb.rows) {
                scroll();
                fb.row = fb.rows - 1;
            }
        }
    }

    draw_cell(fb.col, fb.row, ' ', true);
}

void fbcon_get_size(uint32_t *cols, uint32_t *rows)
{
    if (cols != NULL)
        *cols = fb.cols;

    if (rows != NULL)
        *rows = fb.rows;
}
