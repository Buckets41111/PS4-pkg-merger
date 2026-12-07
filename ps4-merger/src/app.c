#include "app.h"
#include <stdio.h>
#include <string.h>
#include "merge.h"

#define W 1920
#define H 1080
#define MARGIN 120
#define CARD_H 150
#define CARD_GAP 18
#define LIST_TOP 250
#define VISIBLE_CARDS 4
#define FOOTER_Y 975
#define REDRAW_US 250000

#define C_BG 0xFF161616u
#define C_CARD 0xFF242424u
#define C_CARD_SEL 0xFF2B3D55u
#define C_ACCENT 0xFF4CC2FFu
#define C_TEXT 0xFFEDEDEDu
#define C_MUTED 0xFF9A9A9Au
#define C_OK 0xFF6CCB5Fu
#define C_WARN 0xFFFFC857u
#define C_ERROR 0xFFFF7B7Bu
#define C_TRACK 0xFF333333u

enum { SCR_LIST, SCR_CONFIRM, SCR_MERGING, SCR_WAITING, SCR_DONE, SCR_ERROR };

static Job jobs[MAX_JOBS];
static int job_count, selected, scroll;
static int screen = SCR_LIST;
static Merge merge;
static char base[256], title[128], message[512], note[256];
static int waiting_part, total_parts;
static uint64_t total_size, waiting_bytes;
static uint64_t started_us, now_us, last_draw_us;

// ---------------------------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------------------------

static void format_size(char *out, size_t size, uint64_t bytes)
{
    if (bytes >= 1000000000ull) snprintf(out, size, "%.2f GB", bytes / 1e9);
    else snprintf(out, size, "%.1f MB", bytes / 1e6);
}

static void format_duration(char *out, size_t size, uint64_t seconds)
{
    if (seconds >= 3600) snprintf(out, size, "%d h %02d min", (int)(seconds / 3600), (int)(seconds / 60 % 60));
    else if (seconds >= 60) snprintf(out, size, "%d min %02d s", (int)(seconds / 60), (int)(seconds % 60));
    else snprintf(out, size, "%d s", (int)seconds);
}

static const char *job_name(const Job *job)
{
    return job->title[0] ? job->title : job->base;
}

static void job_details(const Job *job, char *out, size_t size)
{
    char bytes[32];
    format_size(bytes, sizeof(bytes), job->total_size);
    const char *kind = strcmp(job->category, "gp") == 0 ? "Update" : strcmp(job->category, "ac") == 0 ? "Add-on" : "Game";
    if (job->content_id[0])
        snprintf(out, size, "%s   %s %s   %s", job->content_id, kind, job->version, bytes);
    else
        snprintf(out, size, "%s", job->base);
}

static int next_missing(const Job *job)
{
    for (int n = job->merged + 1; n <= job->total_parts; n++)
        if (!merge_part_available(job, n)) return n;
    return 0;
}

static void job_status(const Job *job, char *out, size_t size, uint32_t *color)
{
    if (job->problem[0]) {
        snprintf(out, size, "%s", job->problem);
        *color = C_ERROR;
        return;
    }
    int missing = next_missing(job);
    if (job->started && job->merged > 0) {
        if (job->merged >= job->total_parts) snprintf(out, size, "All parts joined - press X to finish");
        else if (missing == job->merged + 1) snprintf(out, size, "Joined %d of %d parts - waiting for part %03d", job->merged, job->total_parts, missing);
        else snprintf(out, size, "Joined %d of %d parts - press X to continue", job->merged, job->total_parts);
        *color = C_ACCENT;
    } else if (!missing) {
        snprintf(out, size, "All %d parts found - ready to join", job->total_parts);
        *color = C_OK;
    } else {
        int have = 0;
        for (int n = 1; n <= job->total_parts; n++) have += merge_part_available(job, n);
        snprintf(out, size, "%d of %d parts here - you can start now and add part %03d and the rest later", have, job->total_parts, missing);
        *color = C_WARN;
    }
}

static void rescan(void)
{
    merge_free(jobs, job_count);
    job_count = merge_scan(jobs, MAX_JOBS);
    if (selected >= job_count) selected = job_count > 0 ? job_count - 1 : 0;
}

static Job *find_job(const char *name)
{
    for (int i = 0; i < job_count; i++)
        if (strcmp(jobs[i].base, name) == 0) return &jobs[i];
    return NULL;
}

static void handle(StepResult r)
{
    switch (r) {
    case STEP_WORKING:
        screen = SCR_MERGING;
        break;
    case STEP_WAITING_FOR_PART:
        waiting_part = merge.current;
        waiting_bytes = merge.bytes_done;
        merge_close(&merge);
        screen = SCR_WAITING;
        break;
    case STEP_DONE:
        screen = SCR_DONE;
        break;
    case STEP_ERROR:
        screen = SCR_ERROR;
        break;
    }
}

static void start(Job *job)
{
    snprintf(base, sizeof(base), "%s", job->base);
    snprintf(title, sizeof(title), "%s", job_name(job));
    total_parts = job->total_parts;
    total_size = job->total_size;
    if (job->problem[0]) {
        snprintf(message, sizeof(message), "%s", job->problem);
        screen = SCR_ERROR;
        return;
    }
    started_us = now_us;
    StepResult r = merge_begin(&merge, job, message, sizeof(message));
    if (r == STEP_WORKING && !merge_part_available(job, merge.current)) r = merge_step(&merge, message, sizeof(message));
    handle(r);
}

// ---------------------------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------------------------

void app_init(void)
{
    rescan();
}

int app_busy(void)
{
    return screen == SCR_MERGING;
}

int app_update(unsigned pressed, uint64_t now)
{
    now_us = now;
    switch (screen) {
    case SCR_LIST:
        if ((pressed & BTN_UP) && selected > 0) selected--;
        else if ((pressed & BTN_DOWN) && selected + 1 < job_count) selected++;
        else if (pressed & BTN_TRIANGLE) { note[0] = 0; rescan(); }
        else if ((pressed & BTN_CROSS) && job_count > 0 && !jobs[selected].problem[0]) screen = SCR_CONFIRM;
        else return 0;
        if (selected < scroll) scroll = selected;
        if (selected >= scroll + VISIBLE_CARDS) scroll = selected - VISIBLE_CARDS + 1;
        return 1;

    case SCR_CONFIRM:
        if (pressed & BTN_CROSS) start(&jobs[selected]);
        else if (pressed & BTN_CIRCLE) screen = SCR_LIST;
        else return 0;
        last_draw_us = now;
        return 1;

    case SCR_MERGING:
        if (pressed & BTN_CIRCLE) {
            merge_close(&merge);
            snprintf(note, sizeof(note), "Paused. Select the game and press X to continue where it stopped.");
            rescan();
            screen = SCR_LIST;
            return 1;
        }
        handle(merge_step(&merge, message, sizeof(message)));
        if (screen != SCR_MERGING || now - last_draw_us >= REDRAW_US) {
            last_draw_us = now;
            if (screen != SCR_MERGING) rescan();
            return 1;
        }
        return 0;

    case SCR_WAITING:
        if (pressed & BTN_CROSS) {
            rescan();
            Job *job = find_job(base);
            if (job) start(job);
            else {
                snprintf(message, sizeof(message), "The join for %s was not found anymore.", base);
                screen = SCR_ERROR;
            }
        } else if (pressed & BTN_CIRCLE) {
            rescan();
            screen = SCR_LIST;
        } else {
            return 0;
        }
        return 1;

    default: // done, error
        if (!(pressed & (BTN_CROSS | BTN_CIRCLE))) return 0;
        rescan();
        screen = SCR_LIST;
        return 1;
    }
}

// ---------------------------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------------------------

static void disc(Canvas *c, float cx, float cy, float r, uint32_t color)
{
    for (int y = (int)(cy - r - 1); y <= (int)(cy + r + 1); y++)
        for (int x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            float d2 = dx * dx + dy * dy;
            if (d2 <= (r - 0.5f) * (r - 0.5f)) ui_fill(c, x, y, 1, 1, color);
            else if (d2 <= (r + 0.5f) * (r + 0.5f)) {
                // edge pixel: blend by a cheap coverage estimate
                if (x < 0 || y < 0 || x >= c->width || y >= c->height) continue;
                float cover = (r + 0.5f) - (float)__builtin_sqrtf(d2);
                if (cover <= 0) continue;
                uint32_t *p = c->pixels + (size_t)y * c->pitch + x;
                unsigned a = (unsigned)(cover * 255);
                unsigned inv = 255 - a;
                *p = (color & 0xFF000000u) |
                     ((((color >> 16) & 255) * a + ((*p >> 16) & 255) * inv) / 255) << 16 |
                     ((((color >> 8) & 255) * a + ((*p >> 8) & 255) * inv) / 255) << 8 |
                     (((color & 255) * a + (*p & 255) * inv) / 255);
            }
        }
}

static void line(Canvas *c, float x0, float y0, float x1, float y1, float width, uint32_t color)
{
    float dx = x1 - x0, dy = y1 - y0;
    int steps = (int)(__builtin_sqrtf(dx * dx + dy * dy) * 2) + 1;
    for (int i = 0; i <= steps; i++)
        disc(c, x0 + dx * i / steps, y0 + dy * i / steps, width / 2, color);
}

enum { ICON_CROSS, ICON_CIRCLE, ICON_TRIANGLE };

// A PlayStation face button followed by its label; returns the x after it.
static int hint(Canvas *c, int x, int y, int icon, const char *label)
{
    float cx = x + 24, cy = y + 24;
    disc(c, cx, cy, 24, 0xFF3A3A3Au);
    if (icon == ICON_CROSS) {
        line(c, cx - 10, cy - 10, cx + 10, cy + 10, 4, 0xFF8AB4FFu);
        line(c, cx - 10, cy + 10, cx + 10, cy - 10, 4, 0xFF8AB4FFu);
    } else if (icon == ICON_CIRCLE) {
        disc(c, cx, cy, 12, 0xFFFF7A7Au);
        disc(c, cx, cy, 8, 0xFF3A3A3Au);
    } else {
        line(c, cx, cy - 11, cx + 11, cy + 8, 4, 0xFF5FD3A0u);
        line(c, cx + 11, cy + 8, cx - 11, cy + 8, 4, 0xFF5FD3A0u);
        line(c, cx - 11, cy + 8, cx, cy - 11, 4, 0xFF5FD3A0u);
    }
    int ty = y + 24 - font_body.line_height / 2;
    return ui_text(c, &font_body, x + 64, ty, C_TEXT, label) + 60;
}

// Word-wrapped paragraph; returns the y below it.
static int paragraph(Canvas *c, const Font *f, int x, int y, int width, uint32_t color, const char *text)
{
    char line_buf[512];
    while (*text) {
        if (*text == '\n') {
            y += f->line_height;
            text++;
            continue;
        }
        size_t len = 0, fit = 0;
        while (text[len] && text[len] != '\n') {
            size_t next = len;
            while (text[next] == ' ') next++;
            while (text[next] && text[next] != ' ' && text[next] != '\n') next++;
            if (next >= sizeof(line_buf)) break;
            memcpy(line_buf, text, next);
            line_buf[next] = 0;
            if (ui_text_width(f, line_buf) > width && fit > 0) break;
            fit = len = next;
        }
        if (fit == 0) fit = strlen(text) < sizeof(line_buf) - 1 ? strlen(text) : sizeof(line_buf) - 1;
        memcpy(line_buf, text, fit);
        line_buf[fit] = 0;
        ui_text(c, f, x, y, color, line_buf);
        y += f->line_height;
        text += fit;
        while (*text == ' ') text++;
        if (*text == '\n') text++;
    }
    return y;
}

static void progress_bar(Canvas *c, int y, uint64_t done, uint64_t total)
{
    int w = W - 2 * MARGIN;
    ui_round_rect(c, MARGIN, y, w, 28, 14, C_TRACK);
    int filled = total ? (int)((double)done / (double)total * w) : 0;
    if (filled >= 28) ui_round_rect(c, MARGIN, y, filled, 28, 14, C_ACCENT);
}

static void header(Canvas *c)
{
    ui_text(c, &font_title, MARGIN, 60, C_TEXT, "PKG Merger");
    ui_text(c, &font_small, MARGIN, 60 + font_title.line_height, C_MUTED, "Joins the .pkgpart files made by PkgSplitter on your PC");
}

static void draw_list(Canvas *c)
{
    if (job_count == 0) {
        int y = 380;
        ui_text_center(c, &font_body, W / 2, y, C_TEXT, "No .pkgpart files found");
        paragraph(c, &font_small, 460, y + 80, 1000, C_MUTED,
                  "Copy the parts into /data/pkg_merger (or /data/pkg) with FTP or a file manager, "
                  "or plug in a USB drive with the parts. Then press Triangle to look again.");
    }
    for (int i = scroll; i < job_count && i < scroll + VISIBLE_CARDS; i++) {
        const Job *job = &jobs[i];
        int y = LIST_TOP + (i - scroll) * (CARD_H + CARD_GAP);
        int sel = i == selected;
        ui_round_rect(c, MARGIN, y, W - 2 * MARGIN, CARD_H, 16, sel ? C_CARD_SEL : C_CARD);
        if (sel) ui_round_rect(c, MARGIN, y, 8, CARD_H, 4, C_ACCENT);
        char details[256], status[300];
        uint32_t color;
        job_details(job, details, sizeof(details));
        job_status(job, status, sizeof(status), &color);
        int text_w = W - 2 * MARGIN - 80;
        ui_text_fit(c, &font_body, MARGIN + 40, y + 16, text_w, C_TEXT, job_name(job));
        ui_text_fit(c, &font_small, MARGIN + 40, y + 16 + font_body.line_height, text_w, C_MUTED, details);
        ui_text_fit(c, &font_small, MARGIN + 40, y + 16 + font_body.line_height + font_small.line_height, text_w, color, status);
    }
    if (job_count > VISIBLE_CARDS) {
        char more[64];
        snprintf(more, sizeof(more), "%d of %d", selected + 1, job_count);
        ui_text(c, &font_small, W - MARGIN - ui_text_width(&font_small, more), 190, C_MUTED, more);
    }
    if (note[0]) ui_text(c, &font_small, MARGIN, FOOTER_Y - 70, C_WARN, note);
    int x = MARGIN;
    if (job_count > 0) x = hint(c, x, FOOTER_Y, ICON_CROSS, "Join");
    hint(c, x, FOOTER_Y, ICON_TRIANGLE, "Look again");
}

static void draw_confirm(Canvas *c)
{
    const Job *job = &jobs[selected];
    char bytes[32], text[700];
    format_size(bytes, sizeof(bytes), job->total_size);
    int y = 250;
    ui_text_fit(c, &font_body, MARGIN, y, W - 2 * MARGIN, C_TEXT, job_name(job));
    y += font_body.line_height + 10;
    snprintf(text, sizeof(text), "Joins %d parts (%s) into /data/pkg/%s.pkg", job->total_parts, bytes, job->base);
    y = paragraph(c, &font_small, MARGIN, y, W - 2 * MARGIN, C_MUTED, text) + 40;

    const char *points[] = {
        job->started ? "It continues where it stopped last time."
                     : "Part 001 is moved instead of copied when it is on the console, so that part takes no time.",
        "Each part is deleted from /data as soon as it is joined, so you only need about one part of extra free space.",
        "Parts on a USB drive are read straight from it and left there. Missing parts can be added later: "
        "the join waits for them.",
        "Press Circle at any time to pause. Nothing is lost; it continues from where it stopped.",
    };
    for (size_t i = 0; i < sizeof(points) / sizeof(points[0]); i++) {
        disc(c, MARGIN + 8, y + font_small.line_height / 2.0f, 5, C_ACCENT);
        y = paragraph(c, &font_small, MARGIN + 36, y, W - 2 * MARGIN - 36, C_TEXT, points[i]) + 14;
    }
    int x = hint(c, MARGIN, FOOTER_Y, ICON_CROSS, "Start");
    hint(c, x, FOOTER_Y, ICON_CIRCLE, "Back");
}

static void draw_merging(Canvas *c)
{
    char text[300], done[32], all[32];
    ui_text_fit(c, &font_body, MARGIN, 250, W - 2 * MARGIN, C_TEXT, title);
    ui_text_fit(c, &font_small, MARGIN, 250 + font_body.line_height, W - 2 * MARGIN, C_MUTED, base);

    double fraction = total_size ? (double)merge.bytes_done / (double)total_size : 0;
    snprintf(text, sizeof(text), "%.1f%%", fraction * 100);
    ui_text_center(c, &font_title, W / 2, 430, C_TEXT, text);
    progress_bar(c, 540, merge.bytes_done, total_size);

    format_size(done, sizeof(done), merge.bytes_done);
    format_size(all, sizeof(all), total_size);
    snprintf(text, sizeof(text), "%s of %s", done, all);
    ui_text(c, &font_small, MARGIN, 590, C_TEXT, text);
    snprintf(text, sizeof(text), "Part %d of %d", merge.current > total_parts ? total_parts : merge.current, total_parts);
    ui_text(c, &font_small, W - MARGIN - ui_text_width(&font_small, text), 590, C_TEXT, text);

    double seconds = (now_us - started_us) / 1e6;
    if (merge.bytes_copied > 0 && seconds >= 2) {
        double speed = merge.bytes_copied / seconds;
        char left[48];
        format_duration(left, sizeof(left), (uint64_t)((total_size - merge.bytes_done) / speed));
        snprintf(text, sizeof(text), "%.1f MB/s   -   about %s left", speed / 1e6, left);
    } else {
        snprintf(text, sizeof(text), "Measuring speed...");
    }
    ui_text_center(c, &font_body, W / 2, 680, C_ACCENT, text);
    paragraph(c, &font_small, MARGIN, 800, W - 2 * MARGIN, C_MUTED,
              "Keep this app open: the console won't go to rest mode while joining. "
              "If you pause or close it, joining continues from where it stopped next time.");
    hint(c, MARGIN, FOOTER_Y, ICON_CIRCLE, "Pause");
}

static void draw_waiting(Canvas *c)
{
    char text[700];
    ui_text_fit(c, &font_body, MARGIN, 250, W - 2 * MARGIN, C_TEXT, title);
    snprintf(text, sizeof(text), "Part %03d of %d is not here yet", waiting_part, total_parts);
    ui_text(c, &font_title, MARGIN, 360, C_WARN, text);
    progress_bar(c, 500, waiting_bytes, total_size);
    snprintf(text, sizeof(text),
             "Parts 001 to %03d are joined and safe. Copy %s_%03d.pkgpart into /data/pkg_merger, "
             "or plug in the USB drive that has it, then press X to continue.",
             waiting_part - 1, base, waiting_part);
    paragraph(c, &font_small, MARGIN, 580, W - 2 * MARGIN, C_TEXT, text);
    int x = hint(c, MARGIN, FOOTER_Y, ICON_CROSS, "Continue");
    hint(c, x, FOOTER_Y, ICON_CIRCLE, "Back");
}

static void draw_done(Canvas *c)
{
    char text[700], bytes[32];
    format_size(bytes, sizeof(bytes), total_size);
    ui_text(c, &font_title, MARGIN, 300, C_OK, "Done!");
    ui_text_fit(c, &font_body, MARGIN, 300 + font_title.line_height + 10, W - 2 * MARGIN, C_TEXT, title);
    snprintf(text, sizeof(text),
             "/data/pkg/%s.pkg is ready (%s) and its size matches the package header.\n"
             "Install it from Settings > Debug Settings > Game > Package Installer.\n"
             "Parts that were on a USB drive are still there; you can delete them.",
             base, bytes);
    paragraph(c, &font_small, MARGIN, 520, W - 2 * MARGIN, C_MUTED, text);
    hint(c, MARGIN, FOOTER_Y, ICON_CROSS, "OK");
}

static void draw_error(Canvas *c)
{
    ui_text(c, &font_title, MARGIN, 300, C_ERROR, "Something went wrong");
    int y = paragraph(c, &font_body, MARGIN, 300 + font_title.line_height + 20, W - 2 * MARGIN, C_TEXT, message);
    paragraph(c, &font_small, MARGIN, y + 30, W - 2 * MARGIN, C_MUTED,
              "Nothing is lost: everything joined so far is kept, and joining continues from there once the problem is fixed.");
    hint(c, MARGIN, FOOTER_Y, ICON_CROSS, "OK");
}

void app_render(Canvas *c)
{
    ui_fill(c, 0, 0, c->width, c->height, C_BG);
    header(c);
    switch (screen) {
    case SCR_LIST: draw_list(c); break;
    case SCR_CONFIRM: draw_confirm(c); break;
    case SCR_MERGING: draw_merging(c); break;
    case SCR_WAITING: draw_waiting(c); break;
    case SCR_DONE: draw_done(c); break;
    default: draw_error(c); break;
    }
}
