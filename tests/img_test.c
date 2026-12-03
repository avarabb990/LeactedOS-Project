#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
#include "../imgdec.h"
int main(int argc, char **argv) {
    FILE *f = fopen(argv[1], "rb"); static u8 buf[1 << 20]; u32 n = fread(buf, 1, sizeof buf, f); fclose(f);
    int s = img_decode(buf, n); if (!s) { printf("FAIL\n"); return 1; }
    int w, h; const u32 *p = img_pixels(s - 1, &w, &h);
    FILE *o = fopen(argv[2], "wb"); fprintf(o, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) { u32 c = p[i]; u32 a = c >> 24; int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
        r = (r * a + 255 * (255 - a)) / 255; g = (g * a + 255 * (255 - a)) / 255; b = (b * a + 255 * (255 - a)) / 255; fputc(r, o); fputc(g, o); fputc(b, o); }
    fclose(o); printf("%dx%d\n", w, h); return 0; }
