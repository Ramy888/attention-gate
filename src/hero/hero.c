/* Hero frame: one picture of the whole chain at one moment of a run, drawn only from the run's logs.
 * It reads the logs and writes pixels; it never talks to the gate, so it cannot change a decision.
 *
 *   hero <run dir> --request <id prefix> | --pick <word> [--checker "<text>"] [--label "<text>"]
 *        [--fonts <dir>] [--out file.ppm] [--screen <seconds>]
 *   hero <run dir> --follow --screen <seconds>     live: redraws the newest decision every 0.5 s (QNX Screen)
 *   hero <run dir> --video <fps> [--from <s>] [--to <s>] | ffmpeg -f rawvideo -pix_fmt rgb24 -s 1280x800 -r <fps> -i - out.mp4
 *        video: the run as --follow would have drawn it, one raw RGB frame per 1/fps of log time, from the first
 *        reading (+from s) to the last decision + 2 s (or first reading + to s). Frames go to stdout, nothing to disk.
 *
 * Run dir: readings.log (resmgr), decisions.log (Gatekeeper), actions.log (player), requests.out (request
 * driver), watcher.out (Watcher, for head angles). The moment shown is 0.4 s after the chosen request's decision.
 * --pick <word>: the first request with that word whose decision cites at least 5 readings and which declined for
 * "away" (or, for slower/cancel, was allowed). --out writes a PPM (convert on the Mac: sips -s format png).
 * --screen shows it on QNX Screen for the given seconds (needs Screen; build with -DHERO_SCREEN -lscreen). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "canvas.h"
#ifdef HERO_SCREEN
#include <screen/screen.h>
#endif

#define W 1280
#define H 800
#define MAXR 20000
#define MAXQ 4000

static const rgb_t BG = { 13, 17, 23 }, PANEL = { 22, 27, 34 }, EDGE = { 48, 54, 61 }, TEXT = { 230, 237, 243 },
                   MUTED = { 139, 148, 158 }, GREEN = { 46, 160, 67 }, RED = { 218, 54, 51 },
                   AMBER = { 210, 153, 34 }, BLUE = { 88, 166, 255 }, GREY = { 110, 118, 129 };

typedef struct { uint64_t obs, cap, acc; int state; float yaw, pitch; int has_pose; } rd_t;
typedef struct {
    char id[40], word[16], reason[32];
    uint64_t start, tr, t0, td;
    int allow, decided, ncited, action;
    uint64_t cited[64];
} rq_t;
typedef struct { char id[40]; int action; uint64_t at; } act_t;

/* Latin-1 bytes the font draws as degree and middle dot. Only ever passed through %s: QNX's printf parses the
 * format as multibyte text and stops at a stray byte (seen on the first QNX render). */
static const char DEG[] = "\xb0", DOT[] = "\xb7";

static rd_t rd[MAXR];
static int nrd;
static rq_t rq[MAXQ];
static int nrq;
static act_t act[MAXQ];
static int nact;

static rq_t *find_rq(const char *id) {
    for (int i = 0; i < nrq; i++)
        if (!strcmp(rq[i].id, id)) return &rq[i];
    if (nrq == MAXQ) return NULL;
    memset(&rq[nrq], 0, sizeof rq[nrq]);
    snprintf(rq[nrq].id, sizeof rq[nrq].id, "%s", id);
    return &rq[nrq++];
}

static rd_t *find_rd(uint64_t obs) {
    for (int i = 0; i < nrd; i++)
        if (rd[i].obs == obs) return &rd[i];
    return NULL;
}

static FILE *open_in(const char *dir, const char *name) {
    char p[1024];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    return fopen(p, "r");
}

static int load(const char *dir) {
    char line[8192];
    FILE *f = open_in(dir, "readings.log");
    if (!f) { perror("readings.log"); return -1; }
    while (fgets(line, sizeof line, f) && nrd < MAXR) {
        unsigned long long obs, cap, acc;
        int st;
        if (sscanf(line, "R obs=%llu seq=%*u capture_ns=%llu accept_ns=%llu state=%d", &obs, &cap, &acc, &st) == 4)
            rd[nrd++] = (rd_t){ obs, cap, acc, st, 0, 0, 0 };
    }
    fclose(f);
    if ((f = open_in(dir, "watcher.out"))) {
        while (fgets(line, sizeof line, f)) {
            unsigned long long obs;
            char *y = strstr(line, " yaw="), *p = strstr(line, " pitch=");
            rd_t *r;
            if (sscanf(line, "READING obs=%llu", &obs) == 1 && y && p && (r = find_rd(obs))) {
                r->yaw = strtof(y + 5, NULL);
                r->pitch = strtof(p + 7, NULL);
                r->has_pose = 1;
            }
        }
        fclose(f);
    }
    if (!(f = open_in(dir, "decisions.log"))) { perror("decisions.log"); return -1; }
    while (fgets(line, sizeof line, f)) {
        char id[40], reason[32];
        int allow, action;
        unsigned long long start, t0, td;
        if (sscanf(line, "D %39s %d %d %31s start=%llu t0=%llu td=%llu", id, &allow, &action, reason, &start, &t0,
                   &td) != 7)
            continue;
        rq_t *q = find_rq(id);
        if (!q) continue;
        q->allow = allow;
        q->action = action;
        q->decided = 1;
        q->start = start; q->t0 = t0; q->td = td;
        snprintf(q->reason, sizeof q->reason, "%s", reason);
        char *c = strstr(line, "cited=");
        for (c = c ? c + 6 : NULL; c && *c && *c != '\n' && q->ncited < 64;) {
            q->cited[q->ncited++] = strtoull(c, &c, 10);
            c = strchr(c, ',');
            if (c) c++;
        }
    }
    fclose(f);
    if ((f = open_in(dir, "requests.out"))) {
        while (fgets(line, sizeof line, f)) {
            char id[40], word[16] = "";
            unsigned long long ts, ttr;
            if (sscanf(line, "REQ %39s %llu %llu %*u %*s %*s %15s", id, &ts, &ttr, word) >= 3) {
                rq_t *q = find_rq(id);
                if (q) { q->tr = ttr; snprintf(q->word, sizeof q->word, "%s", word); }
            }
        }
        fclose(f);
    }
    if ((f = open_in(dir, "actions.log"))) {
        while (fgets(line, sizeof line, f) && nact < MAXQ) {
            unsigned long long at;
            if (sscanf(line, "A %39s %d %llu", act[nact].id, &act[nact].action, &at) == 3) act[nact++].at = at;
        }
        fclose(f);
    }
    return 0;
}

static const char *const ACTION_WORD[] = { "", "next", "louder", "quieter", "resume", "faster", "slower", "cancel" };

static const char *word_of(const rq_t *q) {
    if (q->word[0]) return q->word;
    for (int i = 0; i < nact; i++)
        if (!strcmp(act[i].id, q->id) && act[i].action > 0 && act[i].action < 8) return ACTION_WORD[act[i].action];
    return q->action > 0 && q->action < 8 ? ACTION_WORD[q->action] : "?"; /* the D line's action, declines too */
}

static const char *human_reason(const char *r) {
    static const char *const map[][2] = {
        { "allow", "eyes on the road from the first word to the decision" },
        { "reduces-risk", "it only lowers risk, so it is never held back" },
        { "away", "looked away while speaking" },
        { "not-forward-at-onset", "was not looking at the road when speech began" },
        { "eyes-closed", "eyes closed while speaking" },
        { "unknown", "face not visible while speaking" },
        { "no-reading-at-onset", "no camera reading when speech began" },
        { "stale-at-onset", "camera reading too old when speech began" },
        { "stale", "no fresh camera reading at the decision" },
        { "gap", "camera readings stopped for too long" },
        { "expired", "request took too long" },
        { "not-a-command", "not a command" },
        { "no-start", "request was never started" },
        { "attention-unavailable", "attention service did not answer" },
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (!strcmp(map[i][0], r)) return map[i][1];
    return r;
}

static rgb_t state_col(int s) { return s == 0 ? GREEN : s == 1 ? RED : s == 2 ? AMBER : GREY; }

static const rd_t *newest_at(uint64_t t) {
    const rd_t *best = NULL;
    for (int i = 0; i < nrd; i++)
        if (rd[i].acc <= t && rd[i].cap <= t && (!best || rd[i].cap > best->cap)) best = &rd[i];
    return best;
}

static void panel(canvas_t *c, int x, int y, int w, int h, const char *title) {
    canvas_rect(c, x, y, w, h, 14, EDGE, 1);
    canvas_rect(c, x + 1, y + 1, w - 2, h - 2, 13, PANEL, 1);
    if (title) canvas_text(c, FONT_SEMIBOLD, 17, x + 22, y + 34, 0, MUTED, title);
}

static void pill(canvas_t *c, int x, int y, int h, float size, rgb_t col, const char *s) {
    int w = canvas_text_width(FONT_BOLD, size, s) + (int)(size * 1.3f);
    canvas_rect(c, x, y, w, h, h / 2, col, 0.18f);
    canvas_rect(c, x, y, 6, h, 3, col, 0);
    canvas_text(c, FONT_BOLD, size, x + w / 2, y + h / 2 + (int)(size * 0.36f), 1, col, s);
}

/* Driver tile: a top-down view (windscreen ahead, mirrors to the sides), the head and its gaze from the newest
 * reading. MediaPipe yaw + = turned to the driver's left, pitch + = head down. */
static void driver_tile(canvas_t *c, int x, int y, int w, int h, const rd_t *r) {
    panel(c, x, y, w, h, "DRIVER  (camera, newest reading)");
    float cx = x + w / 2.0f, cy = y + 215;
    canvas_line(c, x + 70, y + 92, x + w - 70, y + 92, 5, EDGE, 1);                /* windscreen */
    canvas_text(c, FONT_REGULAR, 14, (int)cx, y + 80, 1, MUTED, "road ahead");
    canvas_rect(c, x + 26, y + 150, 26, 44, 8, EDGE, 1);                          /* left mirror */
    canvas_rect(c, x + w - 52, y + 150, 26, 44, 8, EDGE, 1);                      /* right mirror */
    canvas_text(c, FONT_REGULAR, 13, x + 39, y + 214, 1, MUTED, "L");
    canvas_text(c, FONT_REGULAR, 13, x + w - 39, y + 214, 1, MUTED, "R");
    int st = r ? r->state : 3;
    rgb_t col = state_col(st);
    if (r && r->has_pose) {
        float a = r->yaw * 3.14159265f / 180.0f; /* gaze angle from straight ahead, + to the left */
        float len = 120, gx = cx - sinf(a) * len, gy = cy - cosf(a) * len;
        for (int k = -1; k <= 1; k += 2) /* soft cone */
            canvas_line(c, cx, cy, cx - sinf(a + k * 0.22f) * len * 0.9f, cy - cosf(a + k * 0.22f) * len * 0.9f, 2,
                        col, 0.35f);
        canvas_line(c, cx, cy, gx, gy, 5, col, 1);
        canvas_circle(c, gx, gy, 7, col, 1);
    }
    canvas_circle(c, cx, cy, 34, (rgb_t){ 60, 66, 75 }, 1);
    canvas_ring(c, cx, cy, 34, 3, col, 1);
    const char *s = st == 0 ? "EYES ON THE ROAD" : st == 1 ? "LOOKING AWAY" : st == 2 ? "EYES CLOSED / DOWN" : "NO FACE";
    pill(c, x + (w - canvas_text_width(FONT_BOLD, 20, s) - 26) / 2, y + h - 104, 40, 20, col, s);
    char line[96] = "";
    if (r && r->has_pose)
        snprintf(line, sizeof line, "head %.0f%s %s  %s  %.0f%s %s", fabs(r->yaw), DEG, r->yaw >= 0 ? "left" : "right",
                 DOT, fabs(r->pitch), DEG, r->pitch >= 0 ? "down" : "up");
    canvas_text(c, FONT_REGULAR, 16, (int)cx, y + h - 34, 1, MUTED, line);
}

/* Request card: the word, the evidence strip (every reading the decision cited, by capture time), the verdict. */
static void request_card(canvas_t *c, int x, int y, int w, int h, const rq_t *q) {
    panel(c, x, y, w, h, "VOICE REQUEST");
    if (!q) {
        canvas_text(c, FONT_SEMIBOLD, 30, x + 22, y + 102, 0, MUTED, "listening for a command");
        return;
    }
    char word[40];
    snprintf(word, sizeof word, "\"%s\"", word_of(q));
    canvas_text(c, FONT_BOLD, 54, x + 22, y + 102, 0, TEXT, word);

    /* strip: from 0.8 s before the window opens to 0.5 s after the decision */
    double a = (double)q->t0 - 0.8e9, b = (double)q->td + 0.5e9;
    int sx = x + 40, sw = w - 80, sy = y + 200;
    #define XOF(t) (sx + (int)(((double)(t) - a) / (b - a) * sw))
    canvas_text(c, FONT_SEMIBOLD, 14, sx, y + 146, 0, MUTED, "CAMERA READINGS THE DECISION USED");
    canvas_line(c, sx, sy, sx + sw, sy, 2, EDGE, 1);
    if (q->tr > q->start && q->tr <= q->td) { /* speaking: START to TRANSCRIPT (same clock only: live REQ is the Mac's) */
        canvas_rect(c, XOF(q->start), sy + 30, XOF(q->tr) - XOF(q->start), 10, 5, BLUE, 0.85f);
        canvas_text(c, FONT_REGULAR, 16, XOF(q->start), sy + 64, 0, BLUE, "driver speaking");
    }
    canvas_line(c, XOF(q->t0), sy - 26, XOF(q->t0), sy + 20, 2, MUTED, 0.8f);
    canvas_text(c, FONT_REGULAR, 15, XOF(q->t0), sy - 32, 1, MUTED, "listening from");
    canvas_line(c, XOF(q->td), sy - 26, XOF(q->td), sy + 20, 2, TEXT, 0.9f);
    canvas_text(c, FONT_REGULAR, 15, XOF(q->td), sy - 32, 1, TEXT, "decision");
    for (int i = 0; i < q->ncited; i++) {
        const rd_t *r = find_rd(q->cited[i]);
        if (r) canvas_circle(c, XOF(r->cap), sy, 9, state_col(r->state), 1);
    }
    #undef XOF
    int lx = sx, ly = sy + 98;
    static const struct { int s; const char *t; } legend[] = { { 0, "on the road" }, { 1, "away" },
                                                                { 2, "eyes closed / down" } };
    for (int i = 0; i < 3; i++) {
        canvas_circle(c, lx + 6, ly - 5, 6, state_col(legend[i].s), 1);
        lx += 18 + canvas_text(c, FONT_REGULAR, 16, lx + 18, ly, 0, MUTED, legend[i].t) + 28;
    }

    const char *v = q->allow ? "ALLOWED" : "DECLINED";
    rgb_t col = q->allow ? GREEN : RED;
    int vy = y + h - 104;
    canvas_rect(c, x + 22, vy, w - 44, 84, 12, col, 0.16f);
    canvas_rect(c, x + 22, vy, 8, 84, 4, col, 1);
    int vw = canvas_text(c, FONT_BOLD, 50, x + 50, vy + 61, 0, col, v);
    canvas_text(c, FONT_SEMIBOLD, 26, x + 50 + vw + 26, vy + 54, 0, TEXT, human_reason(q->reason));
}

static void cluster_tile(canvas_t *c, int x, int y, int w, int h, uint64_t t, const rq_t *q) {
    panel(c, x, y, w, h, "CLUSTER  (simulated)");
    int speed = 80, cruise = 0;
    for (int i = 0; i < nact; i++) {
        if (act[i].at > t) continue;
        switch (act[i].action) {
        case 4: cruise = 1; break;
        case 5: speed = speed + 5 > 120 ? 120 : speed + 5; break; /* simulated limits 50-120 km/h */
        case 6: speed = speed - 5 < 50 ? 50 : speed - 5; break;
        case 7: cruise = 0; break;
        }
    }
    char s[64];
    snprintf(s, sizeof s, "%d", speed);
    int sw = canvas_text(c, FONT_BOLD, 64, x + 22, y + 112, 0, TEXT, s);
    canvas_text(c, FONT_SEMIBOLD, 20, x + 30 + sw, y + 112, 0, MUTED, "km/h");
    canvas_text(c, FONT_REGULAR, 16, x + 22, y + 146, 0, cruise ? GREEN : MUTED,
                cruise ? "cruise control on" : "cruise control off");
    if (!q) return;
    snprintf(s, sizeof s, "\"%s\" %s", word_of(q), q->allow ? "carried out" : "not carried out");
    canvas_text(c, FONT_SEMIBOLD, 17, x + 22, y + 176, 0, q->allow ? GREEN : RED, s);
}

static void checker_tile(canvas_t *c, int x, int y, int w, int h, uint64_t t, const char *checker) {
    panel(c, x, y, w, h, "AUDIT");
    int allowed = 0, declined = 0;
    for (int i = 0; i < nrq; i++)
        if (rq[i].decided && rq[i].td <= t) *(rq[i].allow ? &allowed : &declined) += 1;
    char s[96];
    snprintf(s, sizeof s, "%d allowed  %s  %d declined so far", allowed, DOT, declined);
    canvas_text(c, FONT_SEMIBOLD, 22, x + 22, y + 80, 0, TEXT, s);
    canvas_text(c, FONT_REGULAR, 16, x + 22, y + 112, 0, MUTED, "every decision is logged before anything acts");
    if (checker && *checker) {
        canvas_circle(c, x + 30, y + 150, 7, GREEN, 1);
        canvas_text(c, FONT_SEMIBOLD, 17, x + 46, y + 156, 0, TEXT, checker);
    }
}

/* t: the moment shown; 0 = 0.4 s after the request's decision (a still), UINT64_MAX = now (live) */
static void render(canvas_t *c, const rq_t *q, const char *checker, const char *label, uint64_t t) {
    if (!t) t = q->td + 400000000ull;
    canvas_clear(c, BG);
    int tw = canvas_text(c, FONT_BOLD, 30, 40, 56, 0, TEXT, "Attention Gate");
    canvas_text(c, FONT_REGULAR, 19, 40 + tw + 18, 55, 0, MUTED,
                "a voice command runs only if the driver's eyes stayed on the road");
    canvas_text(c, FONT_SEMIBOLD, 16, W - 40, 55, 2, BLUE, "QNX 8.0");
    driver_tile(c, 40, 88, 400, 440, newest_at(t));
    request_card(c, 460, 88, 780, 440, q);
    cluster_tile(c, 40, 548, 400, 200, t, q);
    checker_tile(c, 460, 548, 780, 200, t, checker);
    canvas_text(c, FONT_REGULAR, 14, 40, H - 22, 0, MUTED, label);
}

/* t bounds the live pick: the newest decision made by t. */
static const rq_t *choose(const char *id, const char *pick, uint64_t t) {
    const rq_t *q = NULL;
    for (int i = 0; i < nrq; i++) {
        const rq_t *r = &rq[i];
        if (!r->decided) continue;
        if (!id && !pick && r->td <= t && (!q || r->td > q->td)) q = r; /* live: the newest decision */
        if (q && (id || pick)) break;
        if (id && !strncmp(r->id, id, strlen(id))) q = r;
        if (pick && !strcmp(word_of(r), pick) && r->ncited >= 5 &&
            (r->allow ? !strcmp(r->reason, "reduces-risk") : !strcmp(r->reason, "away")))
            q = r;
    }
    return q;
}

static int write_rgb(const canvas_t *c, FILE *f) {
    for (int y = 0; y < c->h; y++)
        for (int x = 0; x < c->w; x++) {
            const uint8_t *p = c->px + y * c->stride + x * 4;
            uint8_t rgb[3] = { p[2], p[1], p[0] };
            fwrite(rgb, 1, 3, f);
        }
    return ferror(f) ? -1 : 0;
}

static int write_ppm(const canvas_t *c, const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    fprintf(f, "P6\n%d %d\n255\n", c->w, c->h);
    int e = write_rgb(c, f);
    return fclose(f) || e ? -1 : 0;
}

static int video(int fps, double from_s, double to_s, const char *checker, const char *label) {
    if (fps <= 0 || !nrd) { fprintf(stderr, "video: need fps > 0 and readings\n"); return 2; }
    uint64_t t0 = UINT64_MAX, end = 0;
    for (int i = 0; i < nrd; i++) if (rd[i].cap < t0) t0 = rd[i].cap;
    for (int i = 0; i < nrq; i++) if (rq[i].decided && rq[i].td > end) end = rq[i].td;
    end = to_s > 0 ? t0 + (uint64_t)(to_s * 1e9) : (end > t0 ? end : t0) + 2000000000ull;
    uint64_t step = 1000000000ull / (uint64_t)fps, t = t0 + (uint64_t)(from_s * 1e9);
    static uint8_t px[W * H * 4];
    canvas_t c = { px, W, H, W * 4 };
    long n = 0;
    for (; t < end; t += step, n++) {
        render(&c, choose(NULL, NULL, t), checker, label, t);
        if (write_rgb(&c, stdout) != 0) { perror("stdout"); return 1; }
    }
    fprintf(stderr, "video: %ld frames at %d fps, %.2f s of log time from the first reading + %.2f s\n", n, fps,
            n / (double)fps, from_s);
    return fflush(stdout) ? 1 : 0;
}

#ifdef HERO_SCREEN
/* id or pick: one still, held. Neither (--follow): reload the run's logs every 0.5 s and draw the newest decision
 * with the newest reading, until <seconds>. */
static int show(const char *dir, const char *id, const char *pick, const char *checker, const char *label,
                int seconds) {
    screen_context_t ctx;
    screen_window_t win;
    screen_buffer_t bufs[2];
    int usage = SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE, fmt = SCREEN_FORMAT_RGBA8888, size[2] = { W, H };
    if (screen_create_context(&ctx, SCREEN_APPLICATION_CONTEXT) || screen_create_window(&win, ctx) ||
        screen_set_window_property_iv(win, SCREEN_PROPERTY_USAGE, &usage) ||
        screen_set_window_property_iv(win, SCREEN_PROPERTY_FORMAT, &fmt) ||
        screen_set_window_property_iv(win, SCREEN_PROPERTY_BUFFER_SIZE, size) ||
        screen_set_window_property_iv(win, SCREEN_PROPERTY_SIZE, size) || screen_create_window_buffers(win, 2)) {
        perror("screen");
        return 1;
    }
    /* Draw off screen, then copy into the back buffer Screen hands out and post it: a capture never sees a
     * half-drawn frame (seen with one buffer drawn in place, Dec 10). */
    static uint8_t px[W * H * 4];
    canvas_t c = { px, W, H, W * 4 };
    int rect[4] = { 0, 0, W, H }, live = !id && !pick;
    if (live) printf("following %s for %d s\n", dir, seconds);
    else printf("shown, holding %d s\n", seconds);
    fflush(stdout);
    for (int k = 0; k < (live ? seconds * 2 : 1); k++) {
        nrd = nrq = nact = 0;
        if (load(dir) == 0) {
            render(&c, choose(id, pick, UINT64_MAX), checker, label, live ? UINT64_MAX : 0);
            uint8_t *dst;
            int stride;
            if (screen_get_window_property_pv(win, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)bufs) ||
                screen_get_buffer_property_pv(bufs[0], SCREEN_PROPERTY_POINTER, (void **)&dst) ||
                screen_get_buffer_property_iv(bufs[0], SCREEN_PROPERTY_STRIDE, &stride)) {
                perror("screen buffer");
                break;
            }
            for (int y = 0; y < H; y++) memcpy(dst + (size_t)y * stride, px + (size_t)y * W * 4, W * 4);
            screen_post_window(win, bufs[0], 1, rect, 0);
        }
        if (live) nanosleep(&(struct timespec){ 0, 500000000L }, NULL);
    }
    if (!live) sleep((unsigned)seconds);
    screen_destroy_window(win);
    screen_destroy_context(ctx);
    return 0;
}
#endif

int main(int argc, char **argv) {
    const char *dir = NULL, *id = NULL, *pick = NULL, *out = NULL, *fonts = "third_party/fonts";
    const char *checker = "", *label = "Replay of a recorded drive  \xb7  QNX 8.0 in a VM  \xb7  cluster simulated";
    int screen_s = 0, follow = 0, fps = 0;
    double from_s = 0, to_s = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--request") && i + 1 < argc) id = argv[++i];
        else if (!strcmp(argv[i], "--pick") && i + 1 < argc) pick = argv[++i];
        else if (!strcmp(argv[i], "--checker") && i + 1 < argc) checker = argv[++i];
        else if (!strcmp(argv[i], "--label") && i + 1 < argc) label = argv[++i];
        else if (!strcmp(argv[i], "--fonts") && i + 1 < argc) fonts = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "--screen") && i + 1 < argc) screen_s = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--follow")) follow = 1;
        else if (!strcmp(argv[i], "--video") && i + 1 < argc) fps = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--from") && i + 1 < argc) from_s = atof(argv[++i]);
        else if (!strcmp(argv[i], "--to") && i + 1 < argc) to_s = atof(argv[++i]);
        else dir = argv[i];
    }
    if (dir && fps) {
        if (canvas_fonts(fonts) != 0 || load(dir) != 0) return 1;
        return video(fps, from_s, to_s, checker, label);
    }
    if (!dir || (!id && !pick && !(follow && screen_s)) || (!out && !screen_s)) {
        fprintf(stderr, "usage: %s <run dir> --request <id prefix> | --pick <word> [--out f.ppm] [--screen s] | --video <fps>\n",
                argv[0]);
        return 2;
    }
    if (canvas_fonts(fonts) != 0) return 1;
#ifdef HERO_SCREEN
    if (follow) return show(dir, NULL, NULL, checker, label, screen_s);
#endif
    if (load(dir) != 0) return 1;
    const rq_t *q = choose(id, pick, UINT64_MAX);
    if (!q) { fprintf(stderr, "no matching request\n"); return 1; }
    printf("request %s \"%s\" %s %s, %d readings cited\n", q->id, word_of(q), q->allow ? "ALLOW" : "DECLINE",
           q->reason, q->ncited);
    if (out) {
        static uint8_t px[W * H * 4];
        canvas_t c = { px, W, H, W * 4 };
        render(&c, q, checker, label, 0);
        if (write_ppm(&c, out) != 0) { perror(out); return 1; }
    }
#ifdef HERO_SCREEN
    if (screen_s) return show(dir, id, pick, checker, label, screen_s);
#endif
    return 0;
}
