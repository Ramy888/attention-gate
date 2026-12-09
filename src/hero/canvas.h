/* Software canvas for the hero frame: a 32-bit pixel buffer (bytes B, G, R, A in memory, as QNX Screen's
 * RGBA8888 on x86 shows them), filled shapes with soft edges, and TrueType text through stb_truetype. */
#ifndef CANVAS_H
#define CANVAS_H
#include <stdint.h>

typedef struct { uint8_t r, g, b; } rgb_t;
typedef struct {
    uint8_t *px;
    int w, h, stride; /* stride in bytes */
} canvas_t;

enum font_id { FONT_REGULAR, FONT_SEMIBOLD, FONT_BOLD, FONT_N };

int  canvas_fonts(const char *dir); /* loads IBMPlexSans-{Regular,SemiBold,Bold}.ttf; 0 or -1 */
void canvas_clear(canvas_t *c, rgb_t col);
void canvas_rect(canvas_t *c, int x, int y, int w, int h, int radius, rgb_t col, float alpha);
void canvas_circle(canvas_t *c, float cx, float cy, float r, rgb_t col, float alpha);
void canvas_ring(canvas_t *c, float cx, float cy, float r, float width, rgb_t col, float alpha);
void canvas_line(canvas_t *c, float x0, float y0, float x1, float y1, float width, rgb_t col, float alpha);
/* Text with its baseline at y; returns the advance width. align: 0 left, 1 centre, 2 right of x. */
int  canvas_text(canvas_t *c, int font, float size, int x, int y, int align, rgb_t col, const char *s);
int  canvas_text_width(int font, float size, const char *s);

#endif
