#include "merge.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHUNK (16u * 1024 * 1024)

char merge_root[256] = "";

static const char *const SOURCE_DIRS[] = {
    "/data/pkg_merger", "/data/pkg",
    "/mnt/usb0", "/mnt/usb1", "/mnt/usb2", "/mnt/usb3", "/mnt/usb4", "/mnt/usb5", "/mnt/usb6", "/mnt/usb7",
};
#define OUTPUT_DIR "/data/pkg"

// ---------------------------------------------------------------------------------------------
// Files: POSIX on the PS4, the C runtime on Windows (for the PC test)
// ---------------------------------------------------------------------------------------------

#ifdef _WIN32
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>

static int64_t file_size(const char *path)
{
    struct __stat64 st;
    return _stat64(path, &st) == 0 && (st.st_mode & _S_IFREG) ? st.st_size : -1;
}
static int open_read(const char *path) { return _open(path, _O_RDONLY | _O_BINARY); }
static int open_write(const char *path, int create)
{
    return _open(path, _O_WRONLY | _O_BINARY | (create ? _O_CREAT | _O_TRUNC : 0), _S_IREAD | _S_IWRITE);
}
static int64_t seek(int fd, int64_t offset, int whence) { return _lseeki64(fd, offset, whence); }
static long read_some(int fd, void *buf, unsigned n) { return _read(fd, buf, n); }
static long write_some(int fd, const void *buf, unsigned n) { return _write(fd, buf, n); }
static int sync_file(int fd) { return _commit(fd); }
static int truncate_file(int fd, int64_t size) { return _chsize_s(fd, size); }
static void close_file(int fd) { _close(fd); }
static void make_dir(const char *path) { _mkdir(path); }

static void list_dir(const char *dir, void (*found)(const char *dir, const char *name, void *ctx), void *ctx)
{
    char pattern[600];
    snprintf(pattern, sizeof(pattern), "%s/*", dir);
    struct __finddata64_t entry;
    intptr_t h = _findfirst64(pattern, &entry);
    if (h == -1) return;
    do {
        if (!(entry.attrib & _A_SUBDIR)) found(dir, entry.name, ctx);
    } while (_findnext64(h, &entry) == 0);
    _findclose(h);
}
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

static int64_t file_size(const char *path)
{
    // st_size can't be trusted here: the toolchain's struct stat doesn't match the PS4 kernel's
    // layout (its st_size lands on the kernel's st_blocks). st_mode is at the same place in both.
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return -1;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    int64_t size = lseek(fd, 0, SEEK_END);
    close(fd);
    return size;
}
static int open_read(const char *path) { return open(path, O_RDONLY); }
static int open_write(const char *path, int create) { return open(path, O_WRONLY | (create ? O_CREAT | O_TRUNC : 0), 0666); }
static int64_t seek(int fd, int64_t offset, int whence) { return lseek(fd, offset, whence); }
static long read_some(int fd, void *buf, unsigned n) { return read(fd, buf, n); }
static long write_some(int fd, const void *buf, unsigned n) { return write(fd, buf, n); }
static int sync_file(int fd) { return fsync(fd); }
static int truncate_file(int fd, int64_t size) { return ftruncate(fd, size); }
static void close_file(int fd) { close(fd); }
static void make_dir(const char *path) { mkdir(path, 0777); }

static void list_dir(const char *dir, void (*found)(const char *dir, const char *name, void *ctx), void *ctx)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *entry;
    while ((entry = readdir(d)) != NULL) {
        if (entry->d_name[0] != '.') found(dir, entry->d_name, ctx);
    }
    closedir(d);
}
#endif

static void full_path(char *out, size_t size, const char *path)
{
    snprintf(out, size, "%s%s", merge_root, path);
}

static int is_internal(const char *path)
{
    // Parts on the console's own drive are deleted once joined; parts on USB drives are kept.
    char data[300];
    full_path(data, sizeof(data), "/data/");
    return strncmp(path, data, strlen(data)) == 0;
}

static int read_at(int fd, uint64_t offset, void *buf, unsigned size)
{
    if (seek(fd, (int64_t)offset, SEEK_SET) < 0) return -1;
    unsigned got = 0;
    while (got < size) {
        long n = read_some(fd, (char *)buf + got, size - got);
        if (n <= 0) return -1;
        got += (unsigned)n;
    }
    return 0;
}

static int write_all(int fd, const unsigned char *buf, unsigned size)
{
    while (size > 0) {
        long n = write_some(fd, buf, size);
        if (n <= 0) return -1;
        buf += n;
        size -= (unsigned)n;
    }
    return 0;
}

// ---------------------------------------------------------------------------------------------
// PKG header and PARAM.SFO (title, version) from part 1
// ---------------------------------------------------------------------------------------------

static uint32_t be32(const unsigned char *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint64_t be64(const unsigned char *p) { return (uint64_t)be32(p) << 32 | be32(p + 4); }
static uint32_t le32(const unsigned char *p) { return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0]; }
static uint16_t le16(const unsigned char *p) { return (uint16_t)(p[1] << 8 | p[0]); }

static void sfo_string(const unsigned char *sfo, uint32_t size, const char *key, char *out, size_t out_size)
{
    if (size < 20 || memcmp(sfo, "\0PSF", 4) != 0) return;
    uint32_t keys = le32(sfo + 8), data = le32(sfo + 12), count = le32(sfo + 16);
    for (uint32_t i = 0; i < count && 20 + i * 16 + 16 <= size; i++) {
        const unsigned char *e = sfo + 20 + i * 16;
        uint32_t key_at = keys + le16(e), len = le32(e + 4), value_at = data + le32(e + 12);
        if (key_at >= size || value_at + len > size || le16(e + 2) != 0x0204) continue; // 0x0204 = UTF-8 string
        if (strncmp((const char *)sfo + key_at, key, size - key_at) != 0) continue;
        size_t n = len < out_size ? len : out_size - 1;
        memcpy(out, sfo + value_at, n);
        out[n] = 0;
        return;
    }
}

// Reads what the job needs from the start of the package (part 1 or the .merging file).
static int read_pkg_info(Job *job, const char *path)
{
    unsigned char header[0x1000];
    int fd = open_read(path);
    if (fd < 0) return -1;
    if (read_at(fd, 0, header, sizeof(header)) != 0 || memcmp(header, "\x7F" "CNT", 4) != 0) {
        close_file(fd);
        return -1;
    }
    job->total_size = be64(header + 0x430);
    memcpy(job->content_id, header + 0x40, 36);
    job->content_id[36] = 0;

    uint32_t entries = be32(header + 0x10), table = be32(header + 0x18);
    if (entries > 0 && entries < 10000) {
        unsigned char *list = malloc(entries * 32u);
        if (list && read_at(fd, table, list, entries * 32u) == 0) {
            for (uint32_t i = 0; i < entries; i++) {
                const unsigned char *e = list + i * 32;
                uint32_t size = be32(e + 20);
                if (be32(e) != 0x1000 || size == 0 || size > 1024 * 1024) continue; // 0x1000 = PARAM.SFO
                unsigned char *sfo = malloc(size);
                if (sfo && read_at(fd, be32(e + 16), sfo, size) == 0) {
                    sfo_string(sfo, size, "TITLE", job->title, sizeof(job->title));
                    sfo_string(sfo, size, "CATEGORY", job->category, sizeof(job->category));
                    sfo_string(sfo, size, "APP_VER", job->version, sizeof(job->version));
                }
                free(sfo);
                break;
            }
        }
        free(list);
    }
    close_file(fd);
    return 0;
}

// ---------------------------------------------------------------------------------------------
// Scanning
// ---------------------------------------------------------------------------------------------

typedef struct {
    Job *jobs;
    int count, max;
} ScanContext;

static Job *job_for(ScanContext *ctx, const char *base, size_t base_len)
{
    for (int i = 0; i < ctx->count; i++)
        if (strlen(ctx->jobs[i].base) == base_len && strncmp(ctx->jobs[i].base, base, base_len) == 0)
            return &ctx->jobs[i];
    if (ctx->count == ctx->max || base_len >= sizeof(ctx->jobs[0].base)) return NULL;
    Job *job = &ctx->jobs[ctx->count++];
    memset(job, 0, sizeof(*job));
    memcpy(job->base, base, base_len);
    return job;
}

static int ends_with(const char *s, size_t len, const char *suffix)
{
    size_t n = strlen(suffix);
    if (len < n) return 0;
    for (size_t i = 0; i < n; i++) {
        char a = s[len - n + i], b = suffix[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}

static void found_file(const char *dir, const char *name, void *arg)
{
    ScanContext *ctx = arg;
    size_t len = strlen(name);
    char path[600];
    snprintf(path, sizeof(path), "%s/%s", dir, name);

    // <base>_NNN.pkgpart
    if (len > 12 && ends_with(name, len, ".pkgpart") && name[len - 12] == '_') {
        const char *digits = name + len - 11;
        if (digits[0] < '0' || digits[0] > '9' || digits[1] < '0' || digits[1] > '9' || digits[2] < '0' || digits[2] > '9') return;
        int number = (digits[0] - '0') * 100 + (digits[1] - '0') * 10 + (digits[2] - '0');
        Job *job = number >= 1 ? job_for(ctx, name, len - 12) : NULL;
        if (!job || job->part_path[number]) return; // first folder wins: /data before USB
        job->part_path[number] = strdup(path);
        job->part_file_size[number] = (uint64_t)file_size(path);
        job->found++;
        return;
    }
    // <base>.pkg.merging.info: a join in progress
    if (ends_with(name, len, ".pkg.merging.info")) {
        Job *job = job_for(ctx, name, len - strlen(".pkg.merging.info"));
        if (job) job->started = 1;
    }
}

static void output_paths(const Job *job, char *merging, char *info, char *final_path, size_t size)
{
    char dir[300];
    full_path(dir, sizeof(dir), OUTPUT_DIR);
    snprintf(final_path, size, "%s/%s.pkg", dir, job->base);
    snprintf(merging, size, "%s/%s.pkg.merging", dir, job->base);
    snprintf(info, size + 20, "%s/%s.pkg.merging.info", dir, job->base);
}

static int read_info(const char *path, uint64_t *part_size, uint64_t *total_size)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    unsigned long long p = 0, t = 0;
    int ok = fscanf(f, "part_size=%llu\ntotal_size=%llu", &p, &t) == 2;
    fclose(f);
    *part_size = p;
    *total_size = t;
    return ok && p > 0 && t > 0 ? 0 : -1;
}

uint64_t merge_expected_part_size(const Job *job, int part)
{
    if (part < job->total_parts) return job->part_size;
    return job->total_size - (uint64_t)(job->total_parts - 1) * job->part_size;
}

int merge_part_available(const Job *job, int part)
{
    return part >= 1 && part <= MAX_PARTS && job->part_path[part] != NULL;
}

static void check_job(Job *job)
{
    char merging[600], info[620], final_path[600];
    output_paths(job, merging, info, final_path, sizeof(merging));

    if (job->started) {
        if (read_info(info, &job->part_size, &job->total_size) != 0) {
            snprintf(job->problem, sizeof(job->problem), "The progress file %s.pkg.merging.info is damaged.", job->base);
            return;
        }
        int64_t have = file_size(merging);
        if (have < 0) {
            snprintf(job->problem, sizeof(job->problem), "%s.pkg.merging is missing from /data/pkg.", job->base);
            return;
        }
        uint64_t total = job->total_size;
        read_pkg_info(job, merging); // title etc.; sizes stay as recorded
        job->total_size = total;
        job->merged = (uint64_t)have >= job->total_size ? -1 : (int)((uint64_t)have / job->part_size);
    } else {
        if (!job->part_path[1]) {
            snprintf(job->problem, sizeof(job->problem), "Part 001 is missing: it holds the package header, copy it first.");
            return;
        }
        if (read_pkg_info(job, job->part_path[1]) != 0) {
            snprintf(job->problem, sizeof(job->problem), "Part 001 is not the start of a PS4 package.");
            return;
        }
        job->part_size = job->part_file_size[1];
        if (job->part_size > job->total_size) {
            snprintf(job->problem, sizeof(job->problem), "Part 001 is bigger than the whole package.");
            return;
        }
    }
    job->total_parts = (int)((job->total_size + job->part_size - 1) / job->part_size);
    if (job->merged < 0) job->merged = job->total_parts;
    if (job->total_parts > MAX_PARTS) {
        snprintf(job->problem, sizeof(job->problem), "Too many parts (%d).", job->total_parts);
        return;
    }
    for (int n = 1; n <= MAX_PARTS; n++) {
        if (!job->part_path[n] || n <= job->merged) continue;
        if (n > job->total_parts) {
            snprintf(job->problem, sizeof(job->problem), "Part %03d doesn't belong: the package only has %d parts.", n, job->total_parts);
            return;
        }
        if (job->part_file_size[n] != merge_expected_part_size(job, n)) {
            snprintf(job->problem, sizeof(job->problem),
                     "Part %03d has the wrong size. All parts must be made from the same file with the same part size.", n);
            return;
        }
    }
}

int merge_scan(Job *jobs, int max_jobs)
{
    ScanContext ctx = { jobs, 0, max_jobs };
    for (size_t i = 0; i < sizeof(SOURCE_DIRS) / sizeof(SOURCE_DIRS[0]); i++) {
        char dir[300];
        full_path(dir, sizeof(dir), SOURCE_DIRS[i]);
        list_dir(dir, found_file, &ctx);
    }
    for (int i = 0; i < ctx.count; i++)
        check_job(&jobs[i]);
    return ctx.count;
}

void merge_free(Job *jobs, int count)
{
    for (int i = 0; i < count; i++)
        for (int n = 0; n <= MAX_PARTS; n++) {
            free(jobs[i].part_path[n]);
            jobs[i].part_path[n] = NULL;
        }
}

// ---------------------------------------------------------------------------------------------
// Joining
// ---------------------------------------------------------------------------------------------

static StepResult fail(Merge *m, char *error, int size, const char *what, const char *path)
{
    snprintf(error, (size_t)size, "%s: %s (%s)", what, path, strerror(errno));
    merge_close(m);
    return STEP_ERROR;
}

static StepResult finish(Merge *m, char *error, int error_size)
{
    if (sync_file(m->fd_out) != 0) return fail(m, error, error_size, "Can't save", m->out_path);
    close_file(m->fd_out);
    m->fd_out = -1;
    int64_t size = file_size(m->out_path);
    if (size < 0 || (uint64_t)size != m->job->total_size) {
        snprintf(error, (size_t)error_size, "The joined file has the wrong size (%lld instead of %llu bytes).",
                 (long long)size, (unsigned long long)m->job->total_size);
        merge_close(m);
        return STEP_ERROR;
    }
    if (rename(m->out_path, m->final_path) != 0) return fail(m, error, error_size, "Can't rename", m->out_path);
    remove(m->info_path);
    merge_close(m);
    return STEP_DONE;
}

StepResult merge_begin(Merge *m, Job *job, char *error, int error_size)
{
    memset(m, 0, sizeof(*m));
    m->job = job;
    m->fd_in = m->fd_out = -1;
    output_paths(job, m->out_path, m->info_path, m->final_path, sizeof(m->out_path));
    char dir[300];
    full_path(dir, sizeof(dir), OUTPUT_DIR);
    make_dir(dir);

    if (!job->started) {
        if (file_size(m->final_path) >= 0) {
            snprintf(error, (size_t)error_size, "%s.pkg already exists in /data/pkg. Delete or rename it first.", job->base);
            return STEP_ERROR;
        }
        FILE *info = fopen(m->info_path, "w");
        if (!info) return fail(m, error, error_size, "Can't create", m->info_path);
        fprintf(info, "part_size=%llu\ntotal_size=%llu\n", (unsigned long long)job->part_size, (unsigned long long)job->total_size);
        fclose(info);

        // Part 1 on the internal drive: a rename makes it the start of the output instantly.
        if (is_internal(job->part_path[1]) && rename(job->part_path[1], m->out_path) == 0) {
            job->merged = 1;
        } else {
            int fd = open_write(m->out_path, 1);
            if (fd < 0) return fail(m, error, error_size, "Can't create", m->out_path);
            close_file(fd);
            job->merged = 0;
        }
        job->started = 1;
    }

    m->fd_out = open_write(m->out_path, 0);
    if (m->fd_out < 0) return fail(m, error, error_size, "Can't open", m->out_path);
    // A join interrupted in the middle of a part continues from that part's start.
    uint64_t keep = (uint64_t)job->merged * job->part_size;
    if (keep > job->total_size) keep = job->total_size;
    if (truncate_file(m->fd_out, (int64_t)keep) != 0 || seek(m->fd_out, 0, SEEK_END) < 0)
        return fail(m, error, error_size, "Can't prepare", m->out_path);

    // Parts already inside the output but not deleted yet (stopped right after joining one).
    for (int n = 1; n <= job->merged; n++)
        if (job->part_path[n] && is_internal(job->part_path[n]) && job->part_file_size[n] == merge_expected_part_size(job, n))
            remove(job->part_path[n]);

    m->current = job->merged + 1;
    m->bytes_done = keep;
    m->buffer = malloc(CHUNK);
    if (!m->buffer) {
        snprintf(error, (size_t)error_size, "Not enough memory.");
        merge_close(m);
        return STEP_ERROR;
    }
    if (m->current > job->total_parts) return finish(m, error, error_size);
    return STEP_WORKING;
}

StepResult merge_step(Merge *m, char *error, int error_size)
{
    Job *job = m->job;
    uint64_t expected = merge_expected_part_size(job, m->current);
    const char *path = job->part_path[m->current];

    if (m->fd_in < 0) {
        if (!path || file_size(path) < 0) return STEP_WAITING_FOR_PART;
        if ((uint64_t)file_size(path) != expected) {
            snprintf(error, (size_t)error_size, "Part %03d has the wrong size. All parts must be made from the same file with the same part size.", m->current);
            merge_close(m);
            return STEP_ERROR;
        }
        m->fd_in = open_read(path);
        if (m->fd_in < 0) return fail(m, error, error_size, "Can't open", path);
        m->part_done = 0;
    }

    uint64_t left = expected - m->part_done;
    unsigned want = left < CHUNK ? (unsigned)left : CHUNK;
    unsigned got = 0;
    while (got < want) {
        long n = read_some(m->fd_in, m->buffer + got, want - got);
        if (n <= 0) return fail(m, error, error_size, "Can't read", path);
        got += (unsigned)n;
    }
    if (write_all(m->fd_out, m->buffer, got) != 0) return fail(m, error, error_size, "Can't write (is /data full?)", m->out_path);
    m->part_done += got;
    m->bytes_done += got;
    m->bytes_copied += got;

    if (m->part_done == expected) {
        close_file(m->fd_in);
        m->fd_in = -1;
        // Make the part durable before deleting its source, so a crash never loses data.
        if (sync_file(m->fd_out) != 0) return fail(m, error, error_size, "Can't save", m->out_path);
        if (is_internal(path)) remove(path);
        job->merged = m->current;
        m->current++;
        if (m->current > job->total_parts) return finish(m, error, error_size);
    }
    return STEP_WORKING;
}

void merge_close(Merge *m)
{
    if (m->fd_in >= 0) close_file(m->fd_in);
    if (m->fd_out >= 0) close_file(m->fd_out);
    m->fd_in = m->fd_out = -1;
    free(m->buffer);
    m->buffer = NULL;
}
