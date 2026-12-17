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
inline void vita2d_draw_rectangle(float, float, float, float, unsigned) {}
inline void vita2d_draw_line(float, float, float, float, unsigned) {}
inline void vita2d_pgf_draw_text(vita2d_pgf *, int, int, unsigned, float,
                                 const char *) {}
