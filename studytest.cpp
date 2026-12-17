#include "analysis.hpp"
#include <cassert>
using namespace ind;
static bool near(double a, double b, double eps = 1e-9) {
  return fabs(a - b) < eps;
}
static vector<Bar> fromCloses(vector<int> c) {
  vector<Bar> v;
  for (int x : c)
    v.push_back({x, x, x, x});
  return v;
}
static int firstFinite(const Series &s) {
  for (size_t i = 0; i < s.size(); i++)
    if (has(s[i]))
      return int(i);
  return -1;
}
int main() {
  Series x{1, 2, 3, 4, 5};
  auto s = sma(x, 3);
  assert(!has(s[1]) && s[2] == 2 && s[4] == 4);
  auto e = ema(x, 3);
  assert(!has(e[1]) && e[2] == 2 && e[3] == 3 && e[4] == 4);
  // RSI with Wilder smoothing, n = 2: gains 1,1,0 losses 0,0,1.
  auto r = rsi(fromCloses({10, 11, 12, 11}), 2);
  assert(!has(r[1]) && r[2] == 100 && near(r[3], 50));
  assert(rsi(fromCloses(vector<int>(30, 5)), 14).back() == 50);
  // Bands: constant prices have zero width; known deviation otherwise.
  auto b = bands(fromCloses({1, 3, 1, 3}), 4, 2);
  assert(near(b.mid[3], 2) && near(b.up[3], 4) && near(b.lo[3], 0));
  // MACD of a straight line: EMA lag is (n-1)/2, so line = 12.5 - 5.5 = 7.
  vector<int> ramp;
  for (int i = 0; i < 120; i++)
    ramp.push_back(1000 + i);
  auto m = macd(fromCloses(ramp), 12, 26, 9);
  assert(firstFinite(m.line) == 25 && firstFinite(m.signal) == 33);
  assert(near(m.line.back(), 7, 1e-6) && near(m.hist.back(), 0, 1e-6));
  // ATR: every true range is 4 -> 4. Gap from previous close counts.
  vector<Bar> wide;
  for (int i = 0; i < 20; i++)
    wide.push_back({100, 102, 98, 100});
  assert(near(atr(wide, 14).back(), 4));
  wide.push_back({120, 121, 119, 120}); // TR = 121 - 100 = 21
  assert(near(atr(wide, 14).back(), (4. * 13 + 21) / 14));
  // Stochastic: close at the top of the range -> 100; warm-up lengths.
  vector<Bar> up;
  for (int i = 0; i < 40; i++)
    up.push_back({i, i + 1, i, i + 1});
  auto st = stochastic(up, 14, 3, 3);
  assert(firstFinite(st.k) == 15 && firstFinite(st.d) == 17);
  assert(st.k.back() == 100 && st.d.back() == 100);
  // Williams %R: close at high -> 0, at low -> -100.
  assert(williams(up, 14).back() == 0);
  vector<Bar> down = up;
  down.back().c = down[down.size() - 14].l;
  for (auto &bar : down)
    bar.l = min(bar.l, down.back().c);
  assert(williams(down, 14).back() == -100);
  // CCI: flat -> 0, rising -> positive. Classic value for a ramp of n=3:
  // tp 1,2,3 mean 2, mean dev 2/3, (3-2)/(0.015*2/3) = 100.
  assert(cci(fromCloses(vector<int>(30, 7)), 20).back() == 0);
  assert(near(cci(fromCloses({1, 2, 3}), 3).back(), 100));
  // Momentum: 100 * close / close n bars ago.
  auto mo = momentum(fromCloses({100, 0, 0, 110}), 3);
  assert(!has(mo[2]) && near(mo[3], 110));
  // Parabolic SAR: stays below lows in an uptrend, flips above after a crash.
  auto ps = sar(up, .02, .2);
  for (size_t i = 2; i < up.size(); i++)
    assert(ps[i] <= up[i].l);
  auto crash = up;
  crash.push_back({0, 1, -50, -50});
  crash.push_back({-50, -40, -60, -55});
  auto pc = sar(crash, .02, .2);
  assert(pc.back() >= crash.back().h);
  // Every study handles empty and short input without touching bad memory.
  for (int k = 0; k < studyCount; k++) {
    assert(plot({}, k).traces.size() <= 3);
    for (auto &t : plot(fromCloses({5, 6}), k).traces)
      assert(t.v.size() == 2);
    auto p = plot(up, k);
    assert((k == 0) == p.traces.empty());
    assert(p.overlay == (k == 0 || k == 1 || k == 2 || k == 7 || k == 8));
  }
}
