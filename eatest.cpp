// EA core: signals, backtest accounting and live limits, on hand-built bars.
#include "ea.hpp"
#include <cassert>
#include <cstdio>
#include <random>
using namespace ea;

static long long same(long long c) { return c; }
// Quiet bars: range 20 points around 100000, so ATR 14 settles at 20.
static vector<Bar> quiet(int n) {
  vector<Bar> v;
  for (int i = 0; i < n; i++)
    v.push_back({100000, 100010, 99990, 100000});
  return v;
}
static Settings base() {
  Settings s;
  s.strategy = Breakout, s.size = 1, s.stop = 80, s.target = 120, s.maxHold = 10;
  s.maxSpread = 20, s.tradesPerHour = 6, s.dailyLoss = 100000;
  return s;
}

int main() {
  // Breakout: a strong close above the last 15 highs, and only on that bar.
  auto v = quiet(40);
  v.push_back({100000, 100050, 99995, 100045}); // i = 40
  {
    Context c(v);
    assert(signalAt(c, Breakout, 40) == 1);
    assert(signalAt(c, Breakout, 39) == 0 && signalAt(c, Breakout, 10) == 0);
    assert(signalAt(c, Momentum, 40) == 1); // EMA 5 crosses EMA 20 on the same bar
  }
  auto down = quiet(40);
  down.push_back({100000, 100005, 99950, 99955});
  {
    Context c(down);
    assert(signalAt(c, Breakout, 40) == -1);
  }
  // A weak close above the range is ignored (body below half an ATR).
  auto weak = quiet(40);
  weak.push_back({100008, 100020, 100000, 100015});
  {
    Context c(weak);
    assert(signalAt(c, Breakout, 40) == 0);
  }
  // Mean reversion: far below EMA 20 with RSI under 30.
  auto drop = quiet(40);
  for (int k = 0; k < 6; k++) {
    int p = 99990 - k * 15;
    drop.push_back({p + 10, p + 12, p - 8, p - 5});
  }
  {
    Context c(drop);
    int last = int(drop.size()) - 1;
    assert(ind::has(c.rsi14[last]) && c.rsi14[last] < 30);
    assert(signalAt(c, Reversion, last) == 1);
  }

  // Backtest accounting: spread 10 (5 each side), slip 2.
  // Entry at bar 41's open 100040 + 5 + 2 = 100047; target 100167.
  auto t = v;
  t.push_back({100040, 100060, 100030, 100050}); // 41: entry bar, neither level
  t.push_back({100050, 100180, 100040, 100170}); // 42: bid high 100175 >= 100167
  for (int k = 0; k < 5; k++)
    t.push_back({100170, 100175, 100165, 100170});
  auto s = base();
  auto r = backtest(t, s, 10, 2, same);
  assert(r.trades == 1 && r.wins == 1);
  const Trip &f = r.fills[0];
  assert(f.dir == 1 && f.entryBar == 41 && f.entry == 100047 && f.exitBar == 42);
  assert(f.exit == 100167 && f.cents == 120 && std::string(f.why) == "TP");
  assert(r.net == 120 && r.costs == 14 && r.maxDrawdown == 0 && r.curve.size() == 1);
  // Size scales money: 0.05 lots = 5x.
  s.size = 5;
  assert(backtest(t, s, 10, 2, same).net == 600);
  s.size = 1;
  // A bar that reaches both levels counts as a stop, with slippage.
  auto both = v;
  both.push_back({100040, 100200, 99900, 100100});
  for (int k = 0; k < 5; k++)
    both.push_back({100100, 100105, 100095, 100100});
  r = backtest(both, s, 10, 2, same);
  assert(r.trades == 1 && std::string(r.fills[0].why) == "SL");
  assert(r.fills[0].exit == 100047 - 80 - 2 && r.fills[0].cents == -82);
  assert(r.grossLoss == 82 && r.profitFactor() == 0);
  // Time exit after maxHold bars, at the bid close less slippage.
  auto slow = v;
  for (int k = 0; k < 20; k++)
    slow.push_back({100040, 100060, 100030, 100050});
  s.maxHold = 3;
  r = backtest(slow, s, 10, 2, same);
  assert(r.trades >= 1 && std::string(r.fills[0].why) == "Time");
  assert(r.fills[0].exitBar == 43 && r.fills[0].exit == 100050 - 5 - 2);
  s.maxHold = 10;
  // A spread above the limit means no trades at all.
  s.maxSpread = 9;
  assert(backtest(t, s, 10, 2, same).trades == 0);
  s.maxSpread = 20;
  // Shorts pay the spread on the ask side.
  auto st = down;
  st.push_back({99960, 99970, 99950, 99955});
  st.push_back({99955, 99960, 99800, 99820});
  r = backtest(st, s, 10, 0, same);
  assert(r.trades == 1 && r.fills[0].dir == -1 && r.fills[0].entry == 99960 - 5);
  assert(r.fills[0].exit == r.fills[0].entry - 120 && r.fills[0].cents == 120);

  // On noisy data: hourly cap, daily halt, no lookahead.
  std::mt19937 rng(7);
  vector<Bar> noise;
  int p = 110000;
  for (int i = 0; i < 6000; i++) {
    int o = p, step = int(rng() % 41) - 20;
    p = clamp(p + step, 100000, 120000);
    int h = max(o, p) + int(rng() % 15), l = min(o, p) - int(rng() % 15);
    noise.push_back({o, h, l, p});
  }
  for (int k = 0; k < StrategyCount; k++) {
    auto q = base();
    q.strategy = k, q.tradesPerHour = 2, q.stop = 30, q.target = 30, q.maxHold = 2;
    auto rep = backtest(noise, q, 14, 1, same);
    for (size_t a = 0; a < rep.fills.size(); a++) {
      int inHour = 0;
      for (size_t b = 0; b <= a; b++)
        inHour += rep.fills[b].entryBar > rep.fills[a].entryBar - 60;
      assert(inHour <= 2);
      assert(rep.fills[a].entryBar > (a ? rep.fills[a - 1].exitBar : 0));
      assert(rep.fills[a].exitBar - rep.fills[a].entryBar < 2);
    }
    long long sum = 0;
    for (auto &x : rep.fills)
      sum += x.cents;
    assert(sum == rep.net);
    // Signals on a prefix match signals on the full series.
    Context full(noise);
    vector<Bar> prefix(noise.begin(), noise.begin() + 3000);
    Context part(prefix);
    for (int i = 0; i < 3000; i++)
      assert(signalAt(part, k, i) == signalAt(full, k, i));
  }
  auto tight = base();
  tight.strategy = Breakout, tight.dailyLoss = 500, tight.stop = 20, tight.target = 2000,
  tight.tradesPerHour = 30, tight.size = 10;
  auto rep = backtest(noise, tight, 14, 3, same);
  long long dayLoss = 0;
  int day = -1;
  for (auto &x : rep.fills) {
    if (x.entryBar / 1440 != day)
      day = x.entryBar / 1440, dayLoss = 0;
    assert(dayLoss < tight.dailyLoss); // the entry was allowed
    if (x.cents < 0)
      dayLoss -= x.cents;
  }

  // Live limits.
  Limits lim;
  auto ls = base();
  ls.tradesPerHour = 2, ls.dailyLoss = 1000;
  lim.watch(ls, 600, 100000);
  assert(lim.check(ls, 600, 0, 10, true).empty());
  assert(lim.check(ls, 600, 0, 30, true) == "Spread too wide");
  assert(lim.check(ls, 600, 1, 10, true) == "Position already open");
  assert(lim.check(ls, 600, 0, 10, false) == "No price");
  lim.entered(600);
  lim.entered(610);
  assert(lim.check(ls, 620, 0, 10, true) == "Hourly trade limit");
  assert(lim.check(ls, 661, 0, 10, true).empty()); // 600 has left the hour
  lim.watch(ls, 700, 99001);
  assert(!lim.halted);
  lim.watch(ls, 701, 99000); // down $10.00 on the day
  assert(lim.halted && lim.check(ls, 701, 0, 10, true) == "Daily loss limit reached");
  lim.watch(ls, 702, 100000); // recovering doesn't resume trading today
  assert(lim.halted);
  lim.watch(ls, 1440 + 5, 99000); // next day
  assert(!lim.halted && lim.check(ls, 1445, 0, 10, true).empty());

  Settings wild;
  wild.strategy = 7, wild.symbol = -1, wild.size = 0, wild.stop = 1, wild.dailyLoss = 1;
  clampSettings(wild);
  assert(wild.strategy == 1 && wild.symbol == symbolCount - 1 && wild.size == 1 &&
         wild.stop == 20 && wild.dailyLoss == 500);
  // Runner on a scripted venue.
  struct Fake : Venue {
    vector<Bar> bars;
    long long clock = 0, now = 0, eq = 1000000;
    int bid = 100000, ask = 100010, opened = 0, closed = 0;
    bool busy = false, refuse = false;
    std::vector<Position> held;
    bool ready() override { return !busy; }
    void quote(int, int &b, int &a) override { b = bid, a = ask; }
    const vector<Bar> &closedBars(int) override { return bars; }
    long long barClock(int) override { return clock; }
    long long minute() override { return now; }
    long long equity() override { return eq; }
    std::vector<Position> positions(int) override { return held; }
    bool open(const Settings &, int dir, std::string &why) override {
      if (refuse) {
        why = "margin";
        return false;
      }
      opened++;
      held.push_back({"t" + std::to_string(opened), dir, now});
      return true;
    }
    bool close(const Position &p, std::string &) override {
      closed++;
      for (size_t i = 0; i < held.size(); i++)
        if (held[i].id == p.id)
          held.erase(held.begin() + long(i));
      return true;
    }
  } fv;
  fv.bars = v; // ends on a breakout bar
  fv.clock = 40, fv.now = 600;
  Runner run;
  run.s = base();
  run.s.maxHold = 3, run.s.dailyLoss = 1000;
  run.start(fv);
  run.tick(fv);
  assert(fv.opened == 0); // that bar closed before the EA started
  fv.bars = quiet(40);
  fv.clock = 41;
  run.tick(fv);
  assert(fv.opened == 0 && run.status == "Watching");
  fv.bars = v;
  fv.clock = 42;
  fv.busy = true;
  run.tick(fv);
  assert(fv.opened == 0 && run.last == "Skipped buy: Busy");
  fv.busy = false;
  fv.clock = 43;
  run.tick(fv);
  assert(fv.opened == 1 && fv.held.size() == 1 && run.entries == 1);
  fv.clock = 44;
  run.tick(fv); // a second signal while one is open
  assert(fv.opened == 1 && run.last == "Skipped buy: Position already open");
  fv.now = 603; // held 3 minutes
  run.tick(fv);
  assert(fv.closed == 1 && fv.held.empty() && run.exits == 1);
  fv.ask = 100040; // spread 40 > 20
  fv.clock = 45;
  run.tick(fv);
  assert(fv.opened == 1 && run.last == "Skipped buy: Spread too wide");
  fv.ask = 100010;
  fv.refuse = true;
  fv.clock = 46;
  run.tick(fv);
  assert(run.last == "Refused buy: margin" && run.entries == 1);
  fv.refuse = false;
  fv.clock = 47;
  run.tick(fv);
  assert(fv.held.size() == 1);
  fv.eq -= 1000; // the day's loss reaches the limit
  run.tick(fv);
  assert(!run.running && run.closing && run.status == "Halted: daily loss limit");
  run.tick(fv); // closes it
  assert(fv.held.empty() && run.closing);
  run.tick(fv); // sees nothing left (OANDA closes arrive later, so it checks)
  assert(!run.closing);
  fv.clock = 48;
  run.tick(fv);
  assert(fv.opened == 2); // halted: no new trades
  // Kill switch: closes everything, one per tick.
  fv.eq = 1000000;
  run.start(fv);
  fv.held = {{"a", 1, fv.now}, {"b", -1, fv.now}};
  run.stop();
  run.tick(fv);
  assert(fv.held.size() == 1);
  run.tick(fv);
  run.tick(fv);
  assert(fv.held.empty() && !run.closing && run.status == "Stopped");
  std::puts("ea: PASS");
}
