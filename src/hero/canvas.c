#include "canvas.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../third_party/stb/stb_truetype.h"

static stbtt_fontinfo font[FONT_N];
static unsigned char *font_data[FONT_N];

int canvas_fonts(const char *dir) {
    static const char *names[FONT_N] = { "IBMPlexSans-Regular.ttf", "IBMPlexSans-SemiBold.ttf",
                                         "IBMPlexSans-Bold.ttf" };
    for (int i = 0; i < FONT_N; i++) {
        char path[512];
        snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        FILE *f = fopen(path, "rb");
        if (!f) { perror(path); return -1; }
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fseek(f, 0, SEEK_SET);
        font_data[i] = malloc((size_t)n);
        if (!font_data[i] || fread(font_data[i], 1, (size_t)n, f) != (size_t)n) { fclose(f); return -1; }
        fclose(f);
        if (!stbtt_InitFont(&font[i], font_data[i], stbtt_GetFontOffsetForIndex(font_data[i], 0))) return -1;
    }
    return 0;
}

static void blend(canvas_t *c, int x, int y, rgb_t col, float a) {
    if (x < 0 || y < 0 || x >= c->w || y >= c->h || a <= 0) return;
    if (a > 1) a = 1;
    uint8_t *p = c->px + y * c->stride + x * 4;
    p[0] = (uint8_t)(p[0] + (col.b - p[0]) * a + 0.5f);
    p[1] = (uint8_t)(p[1] + (col.g - p[1]) * a + 0.5f);
    p[2] = (uint8_t)(p[2] + (col.r - p[2]) * a + 0.5f);
    p[3] = 0xff;
}

void canvas_clear(canvas_t *c, rgb_t col) {
    for (int y = 0; y < c->h; y++)
        for (int x = 0; x < c->w; x++) {
            uint8_t *p = c->px + y * c->stride + x * 4;
            p[0] = col.b; p[1] = col.g; p[2] = col.r; p[3] = 0xff;
        }
}

static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

/* Rounded rectangle: coverage from the signed distance to the rounded box (one pixel of soft edge). */
void canvas_rect(canvas_t *c, int x, int y, int w, int h, int radius, rgb_t col, float alpha) {
    float r = (float)radius, hw = w / 2.0f, hh = h / 2.0f, cx = x + hw, cy = y + hh;
    for (int py = y; py < y + h; py++)
        for (int px = x; px < x + w; px++) {
            float dx = fabsf(px + 0.5f - cx) - (hw - r), dy = fabsf(py + 0.5f - cy) - (hh - r);
            float out = hypotf(fmaxf(dx, 0), fmaxf(dy, 0)) + fminf(fmaxf(dx, dy), 0) - r;
            blend(c, px, py, col, alpha * clamp01(0.5f - out));
        }
}

void canvas_circle(canvas_t *c, float cx, float cy, float r, rgb_t col, float alpha) {
    for (int py = (int)(cy - r - 1); py <= (int)(cy + r + 1); py++)
        for (int px = (int)(cx - r - 1); px <= (int)(cx + r + 1); px++)
            blend(c, px, py, col, alpha * clamp01(r + 0.5f - hypotf(px + 0.5f - cx, py + 0.5f - cy)));
}

void canvas_ring(canvas_t *c, float cx, float cy, float r, float width, rgb_t col, float alpha) {
    for (int py = (int)(cy - r - width); py <= (int)(cy + r + width); py++)
        for (int px = (int)(cx - r - width); px <= (int)(cx + r + width); px++) {
            float d = fabsf(hypotf(px + 0.5f - cx, py + 0.5f - cy) - r);
            blend(c, px, py, col, alpha * clamp01(width / 2 + 0.5f - d));
        }
}

/* Thick line with round caps: coverage from the distance to the segment. */
void canvas_line(canvas_t *c, float x0, float y0, float x1, float y1, float width, rgb_t col, float alpha) {
    float hw = width / 2, dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
    int xa = (int)(fminf(x0, x1) - hw - 1), xb = (int)(fmaxf(x0, x1) + hw + 1);
    int ya = (int)(fminf(y0, y1) - hw - 1), yb = (int)(fmaxf(y0, y1) + hw + 1);
    for (int py = ya; py <= yb; py++)
        for (int px = xa; px <= xb; px++) {
            float qx = px + 0.5f - x0, qy = py + 0.5f - y0;
            float t = len2 > 0 ? clamp01((qx * dx + qy * dy) / len2) : 0;
            float d = hypotf(qx - t * dx, qy - t * dy);
            blend(c, px, py, col, alpha * clamp01(hw + 0.5f - d));
        }
}

int canvas_text_width(int f, float size, const char *s) {
    float scale = stbtt_ScaleForPixelHeight(&font[f], size), w = 0;
    for (; *s; s++) {
        int adv, lsb;
        stbtt_GetCodepointHMetrics(&font[f], (unsigned char)*s, &adv, &lsb);
        w += adv * scale;
        if (s[1]) w += scale * stbtt_GetCodepointKernAdvance(&font[f], (unsigned char)*s, (unsigned char)s[1]);
    }
    return (int)(w + 0.5f);
}

int canvas_text(canvas_t *c, int f, float size, int x, int y, int align, rgb_t col, const char *s) {
    int width = canvas_text_width(f, size, s);
    float scale = stbtt_ScaleForPixelHeight(&font[f], size);
    float pen = (float)(align == 1 ? x - width / 2 : align == 2 ? x - width : x);
    for (; *s; s++) {
        int ch = (unsigned char)*s, adv, lsb, x0, y0, x1, y1;
        float frac = pen - floorf(pen);
        stbtt_GetCodepointHMetrics(&font[f], ch, &adv, &lsb);
        stbtt_GetCodepointBitmapBoxSubpixel(&font[f], ch, scale, scale, frac, 0, &x0, &y0, &x1, &y1);
        int gw = x1 - x0, gh = y1 - y0;
        if (gw > 0 && gh > 0) {
            unsigned char *g = malloc((size_t)(gw * gh));
            if (g) {
                stbtt_MakeCodepointBitmapSubpixel(&font[f], g, gw, gh, gw, scale, scale, frac, 0, ch);
                for (int j = 0; j < gh; j++)
                    for (int i = 0; i < gw; i++)
                        blend(c, (int)floorf(pen) + x0 + i, y + y0 + j, col, g[j * gw + i] / 255.0f);
                free(g);
            }
        }
        pen += adv * scale;
        if (s[1]) pen += scale * stbtt_GetCodepointKernAdvance(&font[f], ch, (unsigned char)s[1]);
    }
    return width;
}
