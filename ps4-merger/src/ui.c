#include "ui.h"
#include <string.h>
#include "font_data.h" // defines font_small, font_body, font_title

static void clip(const Canvas *c, int *x, int *y, int *w, int *h)
{
    if (*x < 0) { *w += *x; *x = 0; }
    if (*y < 0) { *h += *y; *y = 0; }
    if (*x + *w > c->width) *w = c->width - *x;
    if (*y + *h > c->height) *h = c->height - *y;
}

void ui_fill(Canvas *c, int x, int y, int w, int h, uint32_t color)
{
    clip(c, &x, &y, &w, &h);
    for (int row = 0; row < h; row++) {
        uint32_t *p = c->pixels + (size_t)(y + row) * c->pitch + x;
        for (int col = 0; col < w; col++)
            p[col] = color;
    }
}

static uint32_t blend(uint32_t dst, uint32_t src, unsigned alpha)
{
    unsigned inv = 255 - alpha;
    unsigned r = (((src >> 16) & 255) * alpha + ((dst >> 16) & 255) * inv) / 255;
    unsigned g = (((src >> 8) & 255) * alpha + ((dst >> 8) & 255) * inv) / 255;
    unsigned b = ((src & 255) * alpha + (dst & 255) * inv) / 255;
    return (src & 0xFF000000u) | (r << 16) | (g << 8) | b;
}

void ui_round_rect(Canvas *c, int x, int y, int w, int h, int radius, uint32_t color)
{
    if (radius * 2 > h) radius = h / 2;
    if (radius * 2 > w) radius = w / 2;
    ui_fill(c, x, y + radius, w, h - 2 * radius, color);
    // top and bottom bands with anti-aliased corners
    for (int i = 0; i < radius; i++) {
        for (int j = 0; j < radius; j++) {
            // coverage of pixel (j, i) inside the circle centred at (radius, radius), 4x4 supersampled
            int inside = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++) {
                    float dx = radius - (j + (sx + 0.5f) / 4), dy = radius - (i + (sy + 0.5f) / 4);
                    if (dx * dx + dy * dy <= (float)radius * radius) inside++;
                }
            unsigned alpha = inside * 255 / 16;
            int px[4] = { x + j, x + w - 1 - j, x + j, x + w - 1 - j };
            int py[4] = { y + i, y + i, y + h - 1 - i, y + h - 1 - i };
            for (int k = 0; k < 4; k++) {
                if (px[k] < 0 || py[k] < 0 || px[k] >= c->width || py[k] >= c->height) continue;
                uint32_t *p = c->pixels + (size_t)py[k] * c->pitch + px[k];
                *p = blend(*p, color, alpha);
            }
        }
        ui_fill(c, x + radius, y + i, w - 2 * radius, 1, color);
        ui_fill(c, x + radius, y + h - 1 - i, w - 2 * radius, 1, color);
    }
}

static const Glyph *glyph(const Font *f, unsigned char ch)
{
    if (ch < ' ' || ch > '~') ch = '?';
    return &f->glyphs[ch - ' '];
}

int ui_text_width(const Font *f, const char *text)
{
    int w = 0;
    for (; *text && *text != '\n'; text++) {
        if ((unsigned char)*text >= 0x80 && ((unsigned char)*text & 0xC0) == 0x80)
            continue; // UTF-8 continuation byte: the lead byte already drew one '?'
        w += glyph(f, (unsigned char)*text)->advance;
    }
    return w;
}

int ui_text(Canvas *c, const Font *f, int x, int y, uint32_t color, const char *text)
{
    for (; *text && *text != '\n'; text++) {
        unsigned char ch = (unsigned char)*text;
        if (ch >= 0x80 && (ch & 0xC0) == 0x80)
            continue;
        const Glyph *g = glyph(f, ch);
        const unsigned char *bits = f->bits + g->offset;
        for (int row = 0; row < g->h; row++) {
            int py = y + g->y0 + row;
            if (py < 0 || py >= c->height) continue;
            uint32_t *line = c->pixels + (size_t)py * c->pitch;
            for (int col = 0; col < g->w; col++) {
                int px = x + g->x0 + col;
                unsigned a = bits[row * g->w + col];
                if (a == 0 || px < 0 || px >= c->width) continue;
                line[px] = a == 255 ? color : blend(line[px], color, a);
            }
        }
        x += g->advance;
    }
    return x;
}

void ui_text_fit(Canvas *c, const Font *f, int x, int y, int max_width, uint32_t color, const char *text)
{
    if (ui_text_width(f, text) <= max_width) {
        ui_text(c, f, x, y, color, text);
        return;
    }
    char buf[512];
    size_t len = strlen(text);
    if (len > sizeof(buf) - 4) len = sizeof(buf) - 4;
    int ellipsis = ui_text_width(f, "...");
    while (len > 0) {
        memcpy(buf, text, len);
        buf[len] = 0;
        if (ui_text_width(f, buf) + ellipsis <= max_width) break;
        len--;
    }
    memcpy(buf + len, "...", 4);
    ui_text(c, f, x, y, color, buf);
}

void ui_text_center(Canvas *c, const Font *f, int center_x, int y, uint32_t color, const char *text)
{
    ui_text(c, f, center_x - ui_text_width(f, text) / 2, y, color, text);
}
