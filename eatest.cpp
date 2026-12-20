// EA core: the CLAUDE.md strategies, risk sizing, backtest accounting, tick
// momentum and the live runner, on generated and hand-built data.
#include "ea.hpp"
#include <cassert>
#include <cstdio>
#include <random>
using namespace ea;

// Trending and ranging stretches, so every strategy meets its conditions.
static vector<Bar> market(int n, unsigned seed) {
  std::mt19937 rng(seed);
  vector<Bar> v;
  int p = 110000, drift = 0;
  for (int i = 0; i < n; i++) {
    if (i % 400 == 0)
      drift = int(rng() % 7) - 3; // -3..3 points a bar
    int o = p, step = int(rng() % 41) - 20 + drift;
    if (rng() % 150 == 0) // an occasional news candle
      step += (rng() % 2 ? 1 : -1) * int(60 + rng() % 80);
    p = clamp(p + step, 90000, 130000);
    int h = max(o, p) + int(rng() % 12), l = min(o, p) - int(rng() % 12);
    v.push_back({o, h, l, p});
  }
  return v;
}
// Reflects prices about `pivot`: a BUY setup becomes the SELL setup.
static vector<Bar> mirror(const vector<Bar> &v, int pivot) {
  vector<Bar> out;
  for (auto &b : v)
    out.push_back({2 * pivot - b.o, 2 * pivot - b.l, 2 * pivot - b.h, 2 * pivot - b.c});
  return out;
}
static long long usd(long long points) { return points; } // 1 cent a point for 0.01 lot (EURUSD)

static void checkConditions(const Context &c, const Signal &s, int strategy, int i) {
  const Bar &b = c.v[i];
  int d = s.dir;
  switch (strategy) {
  case TrendScalping: {
    int f5 = Context::last(i, 5), f15 = Context::last(i, 15);
    assert((c.m15[f15].c - c.m15ema200[f15]) * d > 0 && (c.m5ema50[f5] - c.m5ema200[f5]) * d > 0);
    assert((c.ema9[i - 1] - c.ema21[i - 1]) * d <= 0 && (c.ema9[i] - c.ema21[i]) * d > 0);
    assert(c.adx[i] > 20 && (b.c - b.o) * d > 0);
    assert(d > 0 ? c.rsi[i] >= 50 && c.rsi[i] <= 70 : c.rsi[i] >= 30 && c.rsi[i] <= 50);
    assert(s.stopDistance == int(1.2 * c.atr[i]) && s.targetDistance == int(2 * c.atr[i]) && s.holdSeconds == 900);
    break;
  }
  case EmaPullback:
    assert((c.ema20[i] - c.ema50[i]) * d > 0 && (c.ema50[i] - c.ema200[i]) * d > 0);
    assert((b.c - c.ema20[i]) * d > 0 && (b.c - b.o) * d > 0 && (c.rsi[i] - 50) * d > 0);
    assert((c.v[i - 1].c - c.ema20[i - 1]) * d <= 0);
    assert(s.targetR == 2 && (b.c - s.stopPrice) * d > 0);
    break;
  case BollingerReversion: {
    const Bar &p = c.v[i - 1];
    assert(d > 0 ? p.c < c.bb.lo[i - 1] && c.rsi[i - 1] < 30 : p.c > c.bb.up[i - 1] && c.rsi[i - 1] > 70);
    assert(c.adx[i - 1] < 20 && b.c > c.bb.lo[i] && b.c < c.bb.up[i]);
    assert(s.targetPrice == int(lround(c.bb.mid[i])) && s.stopDistance == int(1.5 * c.atr[i]));
    break;
  }
  case LiquiditySweep:
  case BreakoutRetest:
    assert(s.targetR == 2 && s.stopPrice > 0);
    break;
  }
}

int main() {
  // ---- strategies on generated markets
  auto v = market(20000, 11);
  Context c(v);
  auto m = mirror(v, 110000);
  Context cm(m);
  int fired[StrategyCount] = {};
  for (int k = 0; k < StrategyCount; k++) {
    if (k == AdaptiveMomentum)
      continue;
    for (int i = warmup; i < int(v.size()); i++) {
      Signal s = signalAt(c, k, i, 10, 12);
      Signal r = signalAt(cm, k, i, 10, 12);
      // BUY and SELL are exact mirrors (RSI reflected about 50).
      assert(r.dir == -s.dir);
      if (!s.dir)
        continue;
      fired[k]++;
      assert(!s.reason.empty());
      checkConditions(c, s, s.strategy, i);
    }
  }
  for (int k = 0; k < StrategyCount; k++)
    if (k != AdaptiveMomentum) {
      std::printf("  %-20s %d signals in 20,000 bars\n", strategyNames[k], fired[k]);
      assert(fired[k] > 0);
    }
  // No lookahead: signals on a prefix match the full series.
  {
    vector<Bar> prefix(v.begin(), v.begin() + 9000);
    Context cp(prefix);
    for (int k = 0; k < StrategyCount; k++)
      if (k != AdaptiveMomentum)
        for (int i = warmup; i < 9000; i++)
          assert(signalAt(cp, k, i, 10, 12).dir == signalAt(c, k, i, 10, 12).dir);
  }
  // Higher timeframes only use completed M1 bars.
  assert(Context::last(14, 15) == 0 && Context::last(13, 15) == -1 && Context::last(29, 15) == 1);
  assert(aggregate(vector<Bar>(14, Bar{1, 2, 0, 1}), 15).empty());
  // Hybrid: never trades when the spread is over the limit.
  for (int i = warmup; i < 3000; i++)
    assert(!signalAt(c, HybridAdaptive, i, 13, 12).dir);

  // ---- hand-built: Bollinger reversion
  {
    vector<Bar> b;
    for (int i = 0; i < 60; i++) // quiet range: ADX low
      b.push_back({100000 + (i % 2) * 6, 100010, 99990, 100000 + ((i + 1) % 2) * 6});
    for (int i = 0; i < 4; i++) // slide down to below the lower band
      b.push_back({b.back().c, b.back().c + 2, b.back().c - 14, b.back().c - 12});
    int last = int(b.size()) - 1;
    Context cb(b);
    if (b[last].c < cb.bb.lo[last] && cb.rsi[last] < 30 && cb.adx[last] < 20) {
      b.push_back({b.back().c, 100002, b.back().c - 1, 99996}); // back inside
      Context cb2(b);
      Signal s = signalAt(cb2, BollingerReversion, last + 1);
      assert(s.dir == 1 && s.targetPrice == int(lround(cb2.bb.mid[last + 1])));
    }
  }

  // ---- sizing (conservative: 0.5% risk, 2% daily, 10% drawdown)
  Settings st;
  st.profile = Conservative;
  // $10.00 equity risks 5 cents; a 20-point stop costs 20 cents on 0.01 lot: skip.
  Sizing z = size(st, 1000, 1000, 1000, 20, usd);
  assert(z.size == 0 && z.why == "Minimum lot over budget" && z.budget == 5 && z.minimumCapital == 4000);
  // $1,000 risks $5.00: 25 hundredths of a lot at 20 points, planned $5.00.
  z = size(st, 100000, 100000, 100000, 20, usd);
  assert(z.size == 25 && z.planned == 500);
  // After a $15 loss today only $5 of the $20 daily budget is left.
  z = size(st, 98500, 100000, 100000, 20, usd);
  assert(z.budget == 493 && z.size == 24); // min(0.5% of $985 = 492.5, $5.00 left today)
  z = size(st, 98000, 100000, 100000, 20, usd);
  assert(z.size == 0);
  // Drawdown: 10% below the peak leaves nothing.
  z = size(st, 90000, 90000, 100000, 20, usd);
  assert(z.size == 0);
  st.profile = Aggressive;
  assert(size(st, 100000, 100000, 100000, 20, usd).size == 100); // capped at 1 lot

  // ---- backtest accounting
  st = Settings{};
  st.strategy = BollingerReversion;
  st.profile = Moderate;
  st.maxSpread = 30;
  auto rep = backtest(v, st, 10, 2, 100000, usd);
  long long sum = 0;
  for (auto &f : rep.fills) {
    sum += f.cents;
    assert(f.size >= 1 && f.size <= 100 && f.exitBar >= f.entryBar);
  }
  assert(sum == rep.net && rep.trades == int(rep.fills.size()) && !rep.needsTicks);
  assert(rep.maxDrawdownPct < 15.01 || rep.halted);
  // Spread over the limit: no trades, all rejections counted.
  st.maxSpread = 5;
  rep = backtest(v, st, 10, 2, 100000, usd);
  assert(rep.trades == 0 && rep.rejected["Spread too wide"] > 0);
  // Daily entry cap.
  st = Settings{};
  st.strategy = HybridAdaptive, st.maxSpread = 30, st.profile = Conservative, st.cooldown = 0;
  rep = backtest(v, st, 10, 2, 1000000, usd);
  std::map<int, int> perDay;
  for (auto &f : rep.fills)
    assert(++perDay[f.entryBar / 1440] <= 5);
  // A tiny account can't take a 0.01 lot within 0.5% risk: no trades, capital reported.
  rep = backtest(v, st, 10, 2, 1000, usd);
  assert(rep.trades == 0 && rep.minimumCapital > 1000 && rep.rejected["Minimum lot over budget"] > 0);
  // Adaptive momentum needs ticks: the report says so instead of inventing results.
  st.strategy = AdaptiveMomentum;
  rep = backtest(v, st, 10, 2, 100000, usd);
  assert(rep.needsTicks && rep.trades == 0);

  // ---- ticks
  TickBuffer t;
  t.push(1000, 110000, 110010);
  t.push(1000, 110000, 110010); // duplicate
  t.push(900, 110001, 110011);  // out of order
  assert(t.q.size() == 1);
  // A quiet minute, then a fast run up.
  long long ms = 1000;
  for (int k = 0; k < 120; k++) {
    ms += 500;
    t.push(ms, 110000 + (k % 2) * 2, 110010 + (k % 2) * 2);
  }
  int px = 110000;
  for (int k = 0; k < 24; k++) {
    ms += 120 - k * 3; // ticking faster
    px += 2 + k / 4;   // and accelerating
    t.push(ms, px, px + 10);
  }
  auto x = t.stats(20);
  assert(x.ok && x.up >= 0.95 && x.velocity > 0 && x.acceleration > 0 && x.frequency > x.baseline);
  Settings ms1;
  ms1.maxSpread = 12;
  Signal mo = momentumSignal(t, ms1, 1);
  assert(mo.dir == 1 && mo.stopDistance == 30 && mo.targetDistance == 50 && mo.holdSeconds == 60);
  assert(!momentumSignal(t, ms1, -1).dir); // M1 trend disagrees
  ms1.maxSpread = 9;
  assert(!momentumSignal(t, ms1, 1).dir);  // spread 10 too wide
  assert(!TickBuffer{}.stats(20).ok);

  // ---- live runner on a scripted venue
  struct Fake : Venue {
    vector<Bar> bars;
    long long clock = 0, now = 0, eq = 1000000;
    int bid = 110000, ask = 110010, opened = 0, closed = 0, moved = 0, lastSize = 0, lastStop = 0;
    bool busy = false;
    std::vector<Position> held;
    bool ready() override { return !busy; }
    void quote(int, int &b, int &a) override { b = bid, a = ask; }
    const vector<Bar> &closedBars(int) override { return bars; }
    long long barClock(int) override { return clock; }
    long long nowMs() override { return now; }
    long long equity() override { return eq; }
    long long lossPerLot(int, long long points) override { return points; }
    std::vector<Position> positions(int) override { return held; }
    bool open(int, int dir, int size, int stop, int target, std::string &) override {
      opened++, lastSize = size, lastStop = stop;
      held.push_back({"p" + std::to_string(opened), dir, now, dir > 0 ? ask : bid, stop, target});
      return true;
    }
    bool moveStop(const Position &p, int stop, std::string &) override {
      moved++;
      for (auto &h : held)
        if (h.id == p.id)
          h.stop = stop;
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
  // Bars ending in a Bollinger setup found above, else any bar where the strategy fires.
  int at = -1;
  for (int i = 3000; i < int(v.size()) && at < 0; i++)
    if (signalAt(c, BollingerReversion, i).dir == 1)
      at = i;
  assert(at > 0);
  Runner run;
  run.s = Settings{};
  run.s.strategy = BollingerReversion, run.s.maxSpread = 12, run.s.profile = Moderate, run.s.cooldown = 30;
  fv.bars.assign(v.begin(), v.begin() + at); // up to the bar before the signal
  fv.bid = v[at].c, fv.ask = v[at].c + 10;
  fv.clock = 1, fv.now = 86400000LL * 20000 + 3600000;
  run.start(fv);
  fv.bars.assign(v.begin(), v.begin() + at + 1);
  fv.clock = 2;
  fv.busy = true;
  run.tick(fv);
  assert(fv.opened == 0 && run.rejected["Busy"] == 1);
  fv.busy = false;
  fv.clock = 3; // the same signal bar again counts as a new close for this test
  run.tick(fv);
  assert(fv.opened == 1 && run.entries == 1 && fv.lastSize >= 1);
  // 1% of $10,000 = $100; size = $100 / (risk + 2 points) cents, rounded down.
  long long risk = fv.ask - fv.lastStop;
  assert(fv.lastSize == int(min<long long>(100, 10000 / (risk + 2))));
  run.tick(fv); // adopts the new position as its plan
  assert(run.plans.size() == 1 && run.plans[0].id == "p1");
  // Price reaches 1R: the stop moves to entry once.
  fv.bid = fv.held[0].entry + int(risk) + 1, fv.ask = fv.bid + 10;
  run.tick(fv);
  assert(fv.moved == 1 && fv.held[0].stop == fv.held[0].entry);
  run.tick(fv);
  assert(fv.moved == 1);
  // Max hold (60 s): closed at market.
  fv.now += 61000;
  run.tick(fv);
  assert(fv.closed == 1 && fv.held.empty());
  // Cooldown: no new entry within 30 s of the exit.
  fv.bid = v[at].c, fv.ask = v[at].c + 10;
  fv.clock = 4;
  run.tick(fv);
  assert(fv.opened == 1 && run.rejected["Cooldown"] == 1);
  // Daily loss: 3% of the day's starting equity halts and closes.
  fv.held.push_back({"x", 1, fv.now, 110000, 109000, 112000});
  fv.eq = 1000000 - 30000;
  run.tick(fv);
  assert(!run.running && run.status == "Halted: daily loss limit");
  run.tick(fv);
  run.tick(fv);
  assert(fv.held.empty() && !run.closing);
  // Kill switch.
  fv.eq = 1000000;
  run.start(fv);
  fv.held = {{"a", 1, fv.now, 110000, 0, 0}};
  run.stop("Stopped by kill switch");
  run.tick(fv);
  run.tick(fv);
  assert(fv.held.empty() && !run.closing && run.status == "Stopped by kill switch");

  Settings wild;
  wild.strategy = 9, wild.symbol = -1, wild.profile = 5, wild.maxHold = 1, wild.momentum = 2;
  clampSettings(wild);
  assert(wild.strategy == 2 && wild.symbol == symbolCount - 1 && wild.profile == 2 && wild.maxHold == 10 &&
         wild.momentum == 0.9);
  std::puts("ea: PASS");
}
