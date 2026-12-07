// Software drawing into a 32-bit frame buffer (0xAARRGGBB). Portable: used on the PS4 and by the PC test.
#pragma once
#include <stdint.h>

typedef struct {
    short x0, y0;      // bitmap position relative to the pen (x) and the line top (y)
    short w, h;
    short advance;
    int offset;        // into the font's alpha bits
} Glyph;

typedef struct {
    int line_height;
    const Glyph *glyphs;   // ' ' .. '~'
    const unsigned char *bits;
} Font;

typedef struct {
    uint32_t *pixels;
    int width, height, pitch; // pitch in pixels
} Canvas;

extern const Font font_small, font_body, font_title;

void ui_fill(Canvas *c, int x, int y, int w, int h, uint32_t color);
void ui_round_rect(Canvas *c, int x, int y, int w, int h, int radius, uint32_t color);
int ui_text_width(const Font *f, const char *text);
// Draws one line; stops at '\n'. Returns the x after the text.
int ui_text(Canvas *c, const Font *f, int x, int y, uint32_t color, const char *text);
// Draws text cut with "..." to fit max_width.
void ui_text_fit(Canvas *c, const Font *f, int x, int y, int max_width, uint32_t color, const char *text);
void ui_text_center(Canvas *c, const Font *f, int center_x, int y, uint32_t color, const char *text);
