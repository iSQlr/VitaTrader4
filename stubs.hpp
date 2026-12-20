#pragma once
// Button bits for host tests and the desktop preview, where psp2/ctrl.h is
// absent. The values only need to be distinct; main.cpp never relies on the
// Vita's own numbering.
#include <cstring>
#include <curl/curl.h>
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
  SCE_CTRL_SQUARE = 1024,
  SCE_CTRL_START = 2048
};
