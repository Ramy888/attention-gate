/* Day-2 probe: frame source. Replays fixed-size raw RGB frames from a file (looping) at a fixed
 * rate, stamps each with a sequence number and CLOCK_MONOTONIC, and publishes it in shared memory.
 * Each tick it reads a control file for injected faults:
 *   F1 = no new frames (sequence stops);  F2 = re-deliver the previous frame with its old
 *   seq and capture time;  anything else = normal.
 * Logs "FRAME index seq capture_ns" for every new frame and "FAULT x" on each mode change.
 * Usage: frame_source <frames.rgb> <width> <height> <fps> <control_file>
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "../day1/attn.h"
#include "frames.h"

static char read_mode(const char *path) {
    char buf[8] = {0};
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    return (n >= 2 && buf[0] == 'F' && (buf[1] == '1' || buf[1] == '2')) ? buf[1] : 0;
}

int main(int argc, char **argv) {
    if (argc != 6) {
        fprintf(stderr, "usage: %s <frames.rgb> <width> <height> <fps> <control_file>\n", argv[0]);
        return 2;
    }
    const char *ctl = argv[5];
    uint32_t w = (uint32_t)atoi(argv[2]), h = (uint32_t)atoi(argv[3]);
    double fps = atof(argv[4]);
    size_t fsz = (size_t)w * h * 3;
    if (!w || !h || fps <= 0) { fprintf(stderr, "bad size or fps\n"); return 2; }
    setvbuf(stdout, NULL, _IOLBF, 0);

    FILE *in = fopen(argv[1], "rb");
    if (!in) { perror("open frames"); return 1; }

    size_t total = FRAMES_PIX_OFF + FRAMES_NSLOTS * fsz;
    int sfd = shm_open(FRAMES_SHM, O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (sfd < 0 || ftruncate(sfd, (off_t)total) != 0) { perror("shm"); return 1; }
    uint8_t *base = mmap(NULL, total, PROT_READ | PROT_WRITE, MAP_SHARED, sfd, 0);
    if (base == MAP_FAILED) { perror("mmap"); return 1; }
    struct frames_hdr *hdr = (struct frames_hdr *)base;
    memset(hdr, 0, sizeof *hdr);
    hdr->width = w; hdr->height = h; hdr->nslots = FRAMES_NSLOTS;
    __atomic_store_n(&hdr->magic, FRAMES_MAGIC, __ATOMIC_RELEASE);
    printf("READY %s %ux%u %.1f fps pid=%d\n", FRAMES_SHM, w, h, fps, getpid());

    uint64_t seq = 0, index = 0, period = (uint64_t)(1e9 / fps), next = attn_now_ns();
    char mode = 0;
    for (;;) {
        char m = read_mode(ctl);
        if (m != mode) { printf("FAULT %s\n", m ? (m == '1' ? "F1" : "F2") : "none"); mode = m; }

        if (mode == '2' && seq >= 2) {
            /* Re-deliver the previous frame: older seq and capture time, still intact in its slot. */
            __atomic_store_n(&hdr->latest_seq, seq - 1, __ATOMIC_RELEASE);
        } else if (mode != '1') {
            uint64_t next_seq = seq + 1;
            struct frame_meta *meta = &hdr->meta[next_seq % FRAMES_NSLOTS];
            /* Seqlock: mark the slot invalid before touching its pixels; readers re-check meta->seq. */
            __atomic_store_n(&meta->seq, 0, __ATOMIC_RELAXED);
            __atomic_thread_fence(__ATOMIC_RELEASE);
            uint8_t *dst = base + FRAMES_PIX_OFF + (next_seq % FRAMES_NSLOTS) * fsz;
            if (fread(dst, 1, fsz, in) != fsz) {           /* end of file: loop */
                rewind(in); index = 0;
                if (fread(dst, 1, fsz, in) != fsz) { fprintf(stderr, "frame file too short\n"); return 1; }
            }
            uint64_t cap = attn_now_ns();
            meta->capture_ns = cap;
            meta->frame_index = index;
            __atomic_store_n(&meta->seq, next_seq, __ATOMIC_RELEASE);
            __atomic_store_n(&hdr->latest_seq, next_seq, __ATOMIC_RELEASE); /* publish last */
            seq = next_seq;
            printf("FRAME %llu %llu %llu\n", (unsigned long long)index, (unsigned long long)seq,
                   (unsigned long long)cap);
            index++;
        }

        next += period;
        uint64_t now = attn_now_ns();
        if (next > now) {
            struct timespec ts = { (time_t)((next - now) / 1000000000ull), (long)((next - now) % 1000000000ull) };
            nanosleep(&ts, NULL);
        } else {
            next = now;
        }
    }
}
