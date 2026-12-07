// PC test for the merger: runs the real joining and drawing code against a folder that stands in
// for the PS4's drives (<root>/data/pkg_merger, <root>/data/pkg, <root>/mnt/usb0, ...).
//   test <root> list                 print what the scan finds
//   test <root> join [max_chunks]    join the first game; max_chunks stops early like a power cut
//   test <root> shots <prefix> [keys] press keys (x o t u d, '.' = one update) and save screens as BMP
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/app.h"
#include "../src/merge.h"

static Job jobs[MAX_JOBS];

static void save_bmp(const Canvas *c, const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    int row = c->width * 3, size = 54 + row * c->height;
    unsigned char h[54] = { 'B', 'M' };
    *(int *)(h + 2) = size; *(int *)(h + 10) = 54; *(int *)(h + 14) = 40;
    *(int *)(h + 18) = c->width; *(int *)(h + 22) = c->height;
    *(short *)(h + 26) = 1; *(short *)(h + 28) = 24;
    fwrite(h, 1, 54, f);
    unsigned char *line = malloc(row);
    for (int y = c->height - 1; y >= 0; y--) {
        for (int x = 0; x < c->width; x++) {
            uint32_t p = c->pixels[y * c->pitch + x];
            line[x * 3] = p & 255; line[x * 3 + 1] = (p >> 8) & 255; line[x * 3 + 2] = (p >> 16) & 255;
        }
        fwrite(line, 1, row, f);
    }
    free(line);
    fclose(f);
}

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    snprintf(merge_root, sizeof(merge_root), "%s", argv[1]);

    if (strcmp(argv[2], "list") == 0) {
        int n = merge_scan(jobs, MAX_JOBS);
        for (int i = 0; i < n; i++)
            printf("%s | title=%s | id=%s | cat=%s ver=%s | total=%llu part=%llu parts=%d found=%d started=%d merged=%d | problem=%s\n",
                   jobs[i].base, jobs[i].title, jobs[i].content_id, jobs[i].category, jobs[i].version,
                   (unsigned long long)jobs[i].total_size, (unsigned long long)jobs[i].part_size, jobs[i].total_parts,
                   jobs[i].found, jobs[i].started, jobs[i].merged, jobs[i].problem);
        return 0;
    }

    if (strcmp(argv[2], "join") == 0) {
        long max_chunks = argc > 3 ? atol(argv[3]) : -1;
        if (merge_scan(jobs, MAX_JOBS) < 1) { puts("no job"); return 1; }
        Merge m;
        char error[512] = "";
        StepResult r = merge_begin(&m, &jobs[0], error, sizeof(error));
        long chunks = 0;
        while (r == STEP_WORKING) {
            if (max_chunks >= 0 && chunks == max_chunks) {
                printf("STOPPED after %ld chunks at part %d, %llu bytes in output\n", chunks, m.current, (unsigned long long)m.bytes_done);
                merge_close(&m);
                return 0;
            }
            r = merge_step(&m, error, sizeof(error));
            chunks++;
        }
        const char *names[] = { "WORKING", "WAITING_FOR_PART", "DONE", "ERROR" };
        printf("%s part=%d copied=%llu %s\n", names[r], m.current, (unsigned long long)m.bytes_copied, error);
        if (r == STEP_WAITING_FOR_PART) merge_close(&m);
        return r == STEP_ERROR;
    }

    if (strcmp(argv[2], "shots") == 0 && argc > 3) {
        Canvas c = { malloc(1920 * 1080 * 4), 1920, 1080, 1920 };
        const char *keys = argc > 4 ? argv[4] : "";
        uint64_t now = 0;
        char path[600];
        int shot = 0;
        app_init();
        app_update(0, now);
        app_render(&c);
        snprintf(path, sizeof(path), "%s%02d.bmp", argv[3], shot++);
        save_bmp(&c, path);
        for (const char *k = keys; *k; k++) {
            unsigned b = *k == 'x' ? BTN_CROSS : *k == 'o' ? BTN_CIRCLE : *k == 't' ? BTN_TRIANGLE : *k == 'u' ? BTN_UP : *k == 'd' ? BTN_DOWN : 0;
            now += 300000; // each key/update = 0.3 s of fake time
            app_update(b, now);
            if (*k == '.') continue;
            app_render(&c);
            snprintf(path, sizeof(path), "%s%02d.bmp", argv[3], shot++);
            save_bmp(&c, path);
        }
        return 0;
    }
    return 2;
}
