// Finding .pkgpart files and joining them into a .pkg. Portable: runs on the PS4 and in the PC test.
//
// Parts are <name>_001.pkgpart, <name>_002.pkgpart, ... (as made by PkgSplitter / the original
// splitter). The PKG header in part 1 holds the package's total size, so the number of parts and
// every part's exact size are known and checked before anything is joined.
//
// Joining is resumable and needs little free space:
//   - part 1 is renamed (not copied) into /data/pkg/<name>.pkg.merging when it is on /data;
//   - each next part is appended, synced, and deleted from /data (parts on USB are left alone);
//   - <name>.pkg.merging.info records the part size, so an interrupted join continues later,
//     even when the remaining parts arrive one USB drive at a time;
//   - when all parts are in and the size matches the header, the file becomes <name>.pkg.
#pragma once
#include <stdint.h>

#define MAX_PARTS 999
#define MAX_JOBS 32

typedef struct {
    char base[256];
    char *part_path[MAX_PARTS + 1];   // index = part number; NULL if not found
    uint64_t part_file_size[MAX_PARTS + 1];
    int found;                        // number of parts found
    int started;                      // a .merging file exists
    int merged;                       // parts already inside the .merging file
    uint64_t total_size;              // package size from the PKG header
    uint64_t part_size;
    int total_parts;
    char title[128];
    char content_id[40];
    char category[8];
    char version[16];
    char problem[256];                // why it can't be joined, empty if fine
} Job;

typedef struct {
    Job *job;
    int fd_in, fd_out;
    int current;                      // part being appended
    uint64_t part_done;               // bytes of the current part appended so far
    uint64_t bytes_done;              // bytes in the output
    uint64_t bytes_copied;            // bytes copied in this session (for speed)
    unsigned char *buffer;
    char out_path[600], info_path[620], final_path[600];
} Merge;

typedef enum { STEP_WORKING, STEP_WAITING_FOR_PART, STEP_DONE, STEP_ERROR } StepResult;

// Empty on the PS4; a test folder on the PC.
extern char merge_root[256];

int merge_scan(Job *jobs, int max_jobs);
void merge_free(Job *jobs, int count);
uint64_t merge_expected_part_size(const Job *job, int part);
int merge_part_available(const Job *job, int part);

// Opens (or resumes) the join. Returns STEP_WORKING, STEP_DONE (nothing left to do) or STEP_ERROR.
StepResult merge_begin(Merge *m, Job *job, char *error, int error_size);
// Copies one chunk. On STEP_WAITING_FOR_PART call merge_close, rescan, and merge_begin again.
StepResult merge_step(Merge *m, char *error, int error_size);
// Stops; everything on disk stays resumable.
void merge_close(Merge *m);
