#pragma once
enum Buttons {
  SCE_CTRL_UP = 1,
  SCE_CTRL_DOWN = 2,
  SCE_CTRL_LEFT = 4,
  SCE_CTRL_RIGHT = 8,
  SCE_CTRL_CROSS = 16,
  SCE_CTRL_CIRCLE = 32,
  SCE_CTRL_LTRIGGER = 64,
  SCE_CTRL_RTRIGGER = 128,
  SCE_CTRL_SELECT = 256,
  SCE_CTRL_TRIANGLE = 512,
  SCE_CTRL_SQUARE = 1024
};
struct vita2d_pgf {};
#ifdef HOST_PREVIEW
// Records draw calls so tools/preview.py can render a screen on the host.
#include <cstdio>
inline FILE *previewOut = nullptr;
inline void vita2d_draw_rectangle(float x, float y, float w, float h,
                                  unsigned c) {
  if (previewOut)
    fprintf(previewOut, "R %g %g %g %g %u\n", x, y, w, h, c);
}
inline void vita2d_draw_fill_circle(float x, float y, float r, unsigned c) {
  if (previewOut)
    fprintf(previewOut, "C %g %g %g %u\n", x, y, r, c);
}
inline void vita2d_draw_line(float x0, float y0, float x1, float y1,
                             unsigned c) {
  if (previewOut)
    fprintf(previewOut, "L %g %g %g %g %u\n", x0, y0, x1, y1, c);
}
inline void vita2d_pgf_draw_text(vita2d_pgf *, int x, int y, unsigned c,
                                 float scale, const char *text) {
  if (previewOut)
    fprintf(previewOut, "T %d %d %u %g %s\n", x, y, c, scale, text);
}
#else
inline void vita2d_draw_rectangle(float, float, float, float, unsigned) {}
inline void vita2d_draw_fill_circle(float, float, float, unsigned) {}
inline void vita2d_draw_line(float, float, float, float, unsigned) {}
inline void vita2d_pgf_draw_text(vita2d_pgf *, int, int, unsigned, float,
                                 const char *) {}
#endif
