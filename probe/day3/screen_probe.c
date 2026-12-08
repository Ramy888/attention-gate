/* Spike (c), Dec 8: does a plain C program's Screen window show up in `screenshot`? Opens a 640x360 window,
 * paints three bands (grey, green, red) by writing pixels, posts it, holds it for N seconds.
 * Usage: screen_probe [seconds]      (needs Screen running; see the day-1 notes for the software display) */
#include <screen/screen.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define W 640
#define H 360
#define TRY(x) do { if ((x) != 0) { perror(#x); return 1; } } while (0)

int main(int argc, char **argv) {
    int hold = argc > 1 ? atoi(argv[1]) : 10;
    screen_context_t ctx;
    screen_window_t win;
    screen_buffer_t buf;
    TRY(screen_create_context(&ctx, SCREEN_APPLICATION_CONTEXT));
    TRY(screen_create_window(&win, ctx));
    int usage = SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE, fmt = SCREEN_FORMAT_RGBA8888, size[2] = { W, H };
    TRY(screen_set_window_property_iv(win, SCREEN_PROPERTY_USAGE, &usage));
    TRY(screen_set_window_property_iv(win, SCREEN_PROPERTY_FORMAT, &fmt));
    TRY(screen_set_window_property_iv(win, SCREEN_PROPERTY_BUFFER_SIZE, size));
    TRY(screen_set_window_property_iv(win, SCREEN_PROPERTY_SIZE, size));
    TRY(screen_create_window_buffers(win, 1));
    TRY(screen_get_window_property_pv(win, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)&buf));
    uint8_t *px;
    int stride;
    TRY(screen_get_buffer_property_pv(buf, SCREEN_PROPERTY_POINTER, (void **)&px));
    TRY(screen_get_buffer_property_iv(buf, SCREEN_PROPERTY_STRIDE, &stride));
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            uint8_t *p = px + y * stride + x * 4; /* bytes B, G, R, A in memory for RGBA8888 (little-endian) */
            int band = y * 3 / H;
            p[0] = band == 0 ? 0x40 : 0x20;
            p[1] = band == 0 ? 0x40 : band == 1 ? 0xc0 : 0x20;
            p[2] = band == 0 ? 0x40 : band == 1 ? 0x20 : 0xd0;
            p[3] = 0xff;
        }
    int rect[4] = { 0, 0, W, H };
    TRY(screen_post_window(win, buf, 1, rect, 0));
    printf("posted %dx%d, holding %d s\n", W, H, hold);
    fflush(stdout);
    sleep((unsigned)hold);
    screen_destroy_window(win);
    screen_destroy_context(ctx);
    return 0;
}
