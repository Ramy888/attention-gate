/* Day-2 probe: shared-memory frame slots written by frame_source, read by the Watcher.
 * Two slots. Writer (seqlock): meta.seq = 0, write pixels, meta = {seq,...}, then latest_seq.
 * Reader: L = latest_seq; check meta[L % 2].seq == L before and after copying the pixels.
 * Python reads this layout with struct '<IIIIQ' + 2 x '<QQQ' (72 bytes); pixels start at FRAMES_PIX_OFF. */
#ifndef FRAMES_H
#define FRAMES_H
#include <stdint.h>

#define FRAMES_SHM   "/attn_frames"   /* appears as /dev/shmem/attn_frames */
#define FRAMES_MAGIC 0x46524d53u      /* "FRMS" */
#define FRAMES_NSLOTS 2
#define FRAMES_PIX_OFF 4096

struct frame_meta {
    uint64_t seq;          /* 1, 2, 3... ; slot = seq % FRAMES_NSLOTS */
    uint64_t capture_ns;   /* CLOCK_MONOTONIC when the frame source took the frame */
    uint64_t frame_index;  /* index in the replayed file, for mapping labels */
};

struct frames_hdr {
    uint32_t magic, width, height, nslots;
    uint64_t latest_seq;   /* written last; 0 = nothing published yet */
    struct frame_meta meta[FRAMES_NSLOTS];
};

_Static_assert(sizeof(struct frames_hdr) == 72, "layout must match the Python reader");
#endif
