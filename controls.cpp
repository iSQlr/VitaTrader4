#define HOST_TEST
#include "main.cpp"
#include <cassert>
#include <random>
int main() {
  for (int i = 0; i < 345600; i++)
    e.advance();
  input(SCE_CTRL_SQUARE);
  for (int i = 0; i < 5; i++)
    input(SCE_CTRL_DOWN);
  input(SCE_CTRL_CROSS);
  assert(confirm && e.book().orders.empty());
  input(SCE_CTRL_CROSS);
  assert(e.book().orders.size() == 1);
  input(SCE_CTRL_CROSS);
  assert(manage);
  for (int i = 0; i < 4; i++)
    input(SCE_CTRL_DOWN);
  input(SCE_CTRL_CROSS);
  input(SCE_CTRL_CROSS);
  assert(e.book().orders.empty());
  std::mt19937 rng(123);
  for (int i = 0; i < 25000; i++) {
    input(1u << (rng() % 11));
    if (!paused && page != 2 && !manage) {
      e.advance();
      input(0);
    }
    screen();
    assert(page >= 0 && page < 6 && sym >= 0 && sym < 3);
  }
  // Draw every study on every period, at both ends of the history.
  go(1);
  drawing = false;
  for (int k = 0; k < studyCount; k++)
    for (int f = 0; f < 9; f++)
      for (int off : {0, 512}) {
        indicator = k, frame = f, offset = off;
        screen();
        input(SCE_CTRL_TRIANGLE);
        assert(indicator == (k + 1) % studyCount);
      }
}
