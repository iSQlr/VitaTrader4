#pragma once
// Expert advisor: the seven strategies, risk profiles and trade management of
// the EZ Quantum Scalper specification (CLAUDE.md), ported to VitaTrader4.
//
// Everything runs on completed M1 bars of mid prices (integers in each
// symbol's points), except Adaptive Momentum, which runs on live quotes. A
// signal on bar i is acted on at the open of bar i + 1. M5 and M15 bars are
// built from consecutive completed M1 bars (groups of 5 and 15, counted from
// the start of the series, not clock-aligned), so a higher-timeframe value at
// bar i only uses M1 bars up to i.
//
// Implementation choices the specification leaves open, fixed in advance:
//  - "Prior completed bar confirms a cross": the cross happens between the
//    two most recent completed bars (i - 1 and i).
//  - Liquidity sweep: the signal candle is one of the three bars before the
//    break; the entry is the first later bar whose high breaks the signal
//    candle's high, filled at the next bar's open. Stop = sweep extreme
//    -/+ 0.2 ATR.
//  - EMA pullback: a bar in the previous 5 whose low lies between EMA 50 and
//    EMA 20 counts as the retracement; the signal is the close crossing back
//    over EMA 20 (previous close on the other side), so each setup trades
//    once; the swing window for the stop is the last 10 completed bars, stop
//    one point beyond it.
//  - Breakout retest: the breakout bar is one of the 5 bars before the
//    retest; a close back below level - 0.2 ATR in between invalidates it;
//    stop one point beyond the retest bar's extreme.
//  - Hybrid: regime from ADX 14, ATR 14 and EMA 20/50/200 alignment.
//    Priority when several fire: no-trade conditions, liquidity sweep,
//    breakout retest, trend, pullback, Bollinger. Momentum is chosen only
//    live, when the tick buffer shows rapid directional movement.
//  - Days are 1440 M1 bars in backtests and UTC days live.
#include "analysis.hpp"
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <vector>
namespace ea {
enum Strategy {
  TrendScalping,
  LiquiditySweep,
  EmaPullback,
  BollingerReversion,
  BreakoutRetest,
  AdaptiveMomentum,
  HybridAdaptive,
  StrategyCount
};
inline const char *strategyNames[] = {"Trend scalping",  "Liquidity sweep", "EMA pullback",
                                      "Bollinger reversion", "Breakout retest", "Adaptive momentum",
                                      "Hybrid adaptive"};
inline const char *strategyHelp[] = {
    "M15/M5 trend + M1 EMA 9/21 cross, RSI 50-70, ADX > 20. Stop 1.2 ATR, target 2 ATR, 15 min",
    "Sweep of the 20-bar low that closes back, long wick, RSI back over 30; break of its high. 2R",
    "EMA 20 > 50 > 200, dip into the 20-50 zone, close back above EMA 20 with RSI > 50. 2R",
    "Close outside the 20/2 bands at RSI and ADX extremes, then back inside. Target the middle",
    "Strong close through the 20-bar high, retest within 0.2 ATR within 5 bars, rejection. 2R",
    "Live ticks: 70% of 20 moves one way, rising velocity, M1 EMA 9 > 21. Stop/target in points",
    "Picks one strategy per setup from the market regime (ADX, ATR, EMA alignment)"};
// Risk profiles from the specification's table.
enum Profile { Conservative, Moderate, Aggressive, ProfileCount };
struct ProfileSpec {
  const char *name;
  double risk, dailyLoss, drawdown; // percent of equity
  int dailyEntries;
};
constexpr ProfileSpec profiles[ProfileCount] = {{"Conservative", 0.5, 2, 10, 5},
                                                {"Moderate", 1, 3, 15, 10},
                                                {"Aggressive demo", 2, 5, 20, 15}};
struct Settings {
  int strategy = AdaptiveMomentum, symbol = 0, profile = Conservative;
  int maxSpread = 12;  // points; 1.2 pips on five-digit pairs
  int maxHold = 60;    // seconds, unless the strategy sets its own (trend: 15 min)
  int cooldown = 30;   // seconds after an exit before the next entry
  bool breakEven = true, trailing = false;
  int tickStop = 30, tickTarget = 50; // points: 3 and 5 pips on five-digit pairs
  int tickLookback = 20;
  double momentum = 0.70;
  static constexpr int maxOpen = 1;
};
inline void clampSettings(Settings &s) {
  s.strategy = (s.strategy % StrategyCount + StrategyCount) % StrategyCount;
  s.symbol = (s.symbol % symbolCount + symbolCount) % symbolCount;
  s.profile = (s.profile % ProfileCount + ProfileCount) % ProfileCount;
  s.maxSpread = clamp(s.maxSpread, 1, 1000);
  s.maxHold = clamp(s.maxHold, 10, 3600);
  s.cooldown = clamp(s.cooldown, 0, 3600);
  s.tickStop = clamp(s.tickStop, 5, 5000);
  s.tickTarget = clamp(s.tickTarget, 5, 10000);
  s.tickLookback = clamp(s.tickLookback, 10, 100);
  s.momentum = std::clamp(s.momentum, 0.6, 0.9);
}

// ------------------------------------------------------------------ bars
// Groups of `n` consecutive M1 bars; only complete groups.
inline vector<Bar> aggregate(const vector<Bar> &v, int n) {
  vector<Bar> out;
  for (size_t i = 0; i + n <= v.size(); i += n) {
    Bar b = v[i];
    for (size_t k = i + 1; k < i + n; k++)
      b.h = max(b.h, v[k].h), b.l = min(b.l, v[k].l), b.c = v[k].c;
    out.push_back(b);
  }
  return out;
}
// Indicators for a whole series, computed once.
struct Context {
  const vector<Bar> &v;
  ind::Series ema9, ema20, ema21, ema50, ema200, rsi, atr, adx;
  ind::Bands bb;
  vector<Bar> m5, m15;
  ind::Series m5ema50, m5ema200, m15ema200;
  explicit Context(const vector<Bar> &bars) : v(bars) {
    auto c = ind::closes(bars);
    ema9 = ind::ema(c, 9), ema20 = ind::ema(c, 20), ema21 = ind::ema(c, 21);
    ema50 = ind::ema(c, 50), ema200 = ind::ema(c, 200);
    rsi = ind::rsi(bars, 14), atr = ind::atr(bars, 14), adx = ind::adx(bars, 14);
    bb = ind::bands(bars, 20, 2);
    m5 = aggregate(bars, 5), m15 = aggregate(bars, 15);
    auto c5 = ind::closes(m5), c15 = ind::closes(m15);
    m5ema50 = ind::ema(c5, 50), m5ema200 = ind::ema(c5, 200), m15ema200 = ind::ema(c15, 200);
  }
  // The latest complete M5 / M15 bar at M1 bar i, or -1.
  static int last(int i, int n) { return (i + 1) / n - 1; }
};
// A trade idea. Distances and prices are in points.
struct Signal {
  int dir = 0, strategy = -1;
  std::string reason;
  int stopPrice = 0;     // absolute stop, or 0 to use stopDistance
  int stopDistance = 0;
  double targetR = 0;    // target as a multiple of the entry-to-stop risk
  int targetPrice = 0;   // absolute target (Bollinger middle band), or 0
  int targetDistance = 0;
  int holdSeconds = 0;   // strategy-specific maximum hold, 0 = the setting
};
inline bool has(const ind::Series &s, int i) { return i >= 0 && i < int(s.size()) && ind::has(s[i]); }

inline Signal trendScalping(const Context &c, int i) {
  Signal s;
  int f5 = Context::last(i, 5), f15 = Context::last(i, 15);
  if (i < 1 || !has(c.m15ema200, f15) || !has(c.m5ema200, f5) || !has(c.m5ema50, f5) || !has(c.ema21, i - 1) ||
      !has(c.rsi, i) || !has(c.adx, i) || !has(c.atr, i))
    return s;
  const Bar &b = c.v[i];
  bool up15 = c.m15[f15].c > c.m15ema200[f15], dn15 = c.m15[f15].c < c.m15ema200[f15];
  bool up5 = c.m5ema50[f5] > c.m5ema200[f5], dn5 = c.m5ema50[f5] < c.m5ema200[f5];
  bool crossUp = c.ema9[i - 1] <= c.ema21[i - 1] && c.ema9[i] > c.ema21[i];
  bool crossDn = c.ema9[i - 1] >= c.ema21[i - 1] && c.ema9[i] < c.ema21[i];
  double r = c.rsi[i];
  if (c.adx[i] <= 20)
    return s;
  if (up15 && up5 && crossUp && r >= 50 && r <= 70 && b.c > b.o)
    s.dir = 1, s.reason = "Trend up: M15 > EMA200, M5 EMA50 > 200, EMA 9/21 cross up";
  else if (dn15 && dn5 && crossDn && r >= 30 && r <= 50 && b.c < b.o)
    s.dir = -1, s.reason = "Trend down: M15 < EMA200, M5 EMA50 < 200, EMA 9/21 cross down";
  if (s.dir)
    s.stopDistance = int(1.2 * c.atr[i]), s.targetDistance = int(2 * c.atr[i]), s.holdSeconds = 900;
  return s;
}
// Is bar k a sweep candle? +1 bullish sweep of the low, -1 of the high.
inline int sweepAt(const Context &c, int k) {
  if (k < 21 || !has(c.rsi, k) || !has(c.rsi, k - 1))
    return 0;
  const Bar &b = c.v[k];
  int lo = c.v[k - 20].l, hi = c.v[k - 20].h;
  for (int j = k - 19; j < k; j++)
    lo = min(lo, c.v[j].l), hi = max(hi, c.v[j].h);
  double body = fabs(double(b.c - b.o));
  double lowerWick = min(b.o, b.c) - b.l, upperWick = b.h - max(b.o, b.c);
  if (b.l < lo && b.c > lo && lowerWick >= 1.5 * body && c.rsi[k - 1] <= 30 && c.rsi[k] > 30)
    return 1;
  if (b.h > hi && b.c < hi && upperWick >= 1.5 * body && c.rsi[k - 1] >= 70 && c.rsi[k] < 70)
    return -1;
  return 0;
}
inline Signal liquiditySweep(const Context &c, int i) {
  Signal s;
  for (int k = i - 1; k >= i - 3 && k >= 0; k--) {
    int dir = sweepAt(c, k);
    if (!dir || !has(c.atr, k))
      continue;
    const Bar &sig = c.v[k];
    bool earlier = false; // only the first break counts
    for (int j = k + 1; j < i; j++)
      earlier |= dir > 0 ? c.v[j].h > sig.h : c.v[j].l < sig.l;
    if (earlier)
      return s;
    if (dir > 0 ? c.v[i].h > sig.h : c.v[i].l < sig.l) {
      s.dir = dir;
      s.stopPrice = dir > 0 ? int(sig.l - 0.2 * c.atr[k]) : int(sig.h + 0.2 * c.atr[k]);
      s.targetR = 2;
      s.reason = dir > 0 ? "Swept the 20-bar low, broke the signal high" : "Swept the 20-bar high, broke the signal low";
    }
    return s;
  }
  return s;
}
inline Signal emaPullback(const Context &c, int i) {
  Signal s;
  if (i < 10 || !has(c.ema200, i) || !has(c.rsi, i))
    return s;
  const Bar &b = c.v[i];
  bool up = c.ema20[i] > c.ema50[i] && c.ema50[i] > c.ema200[i];
  bool dn = c.ema20[i] < c.ema50[i] && c.ema50[i] < c.ema200[i];
  bool dipped = false, rallied = false;
  for (int k = i - 5; k < i; k++) {
    if (!has(c.ema50, k))
      continue;
    dipped |= c.v[k].l <= c.ema20[k] && c.v[k].l >= c.ema50[k];
    rallied |= c.v[k].h >= c.ema20[k] && c.v[k].h <= c.ema50[k];
  }
  int lo = b.l, hi = b.h;
  for (int k = i - 9; k <= i; k++)
    lo = min(lo, c.v[k].l), hi = max(hi, c.v[k].h);
  // The close back across EMA 20 is the event, so a setup trades once.
  const Bar &prev = c.v[i - 1];
  if (up && dipped && prev.c <= c.ema20[i - 1] && b.c > c.ema20[i] && b.c > b.o && c.rsi[i] > 50)
    s.dir = 1, s.stopPrice = lo - 1, s.reason = "Uptrend pullback into EMA 20-50, closed back above EMA 20";
  else if (dn && rallied && prev.c >= c.ema20[i - 1] && b.c < c.ema20[i] && b.c < b.o && c.rsi[i] < 50)
    s.dir = -1, s.stopPrice = hi + 1, s.reason = "Downtrend rally into EMA 20-50, closed back below EMA 20";
  if (s.dir)
    s.targetR = 2;
  return s;
}
inline Signal bollingerReversion(const Context &c, int i) {
  Signal s;
  if (i < 1 || !has(c.bb.lo, i) || !has(c.bb.lo, i - 1) || !has(c.rsi, i - 1) || !has(c.adx, i - 1) ||
      !has(c.atr, i))
    return s;
  const Bar &p = c.v[i - 1], &b = c.v[i];
  bool inside = b.c > c.bb.lo[i] && b.c < c.bb.up[i];
  if (p.c < c.bb.lo[i - 1] && c.rsi[i - 1] < 30 && c.adx[i - 1] < 20 && inside)
    s.dir = 1, s.reason = "Closed below the lower band at RSI < 30, ADX < 20, then back inside";
  else if (p.c > c.bb.up[i - 1] && c.rsi[i - 1] > 70 && c.adx[i - 1] < 20 && inside)
    s.dir = -1, s.reason = "Closed above the upper band at RSI > 70, ADX < 20, then back inside";
  if (s.dir)
    s.targetPrice = int(lround(c.bb.mid[i])), s.stopDistance = int(1.5 * c.atr[i]);
  return s;
}
inline Signal breakoutRetest(const Context &c, int i) {
  Signal s;
  for (int k = i - 1; k >= i - 5 && k >= 21; k--) {
    if (!has(c.atr, k))
      continue;
    const Bar &br = c.v[k];
    int hi = c.v[k - 20].h, lo = c.v[k - 20].l;
    for (int j = k - 19; j < k; j++)
      hi = max(hi, c.v[j].h), lo = min(lo, c.v[j].l);
    double body = br.c - br.o, a = c.atr[k];
    int dir = br.c > hi && body > 1.2 * a ? 1 : br.c < lo && -body > 1.2 * a ? -1 : 0;
    if (!dir)
      continue;
    int level = dir > 0 ? hi : lo; // frozen at the breakout
    bool dead = false;
    for (int j = k + 1; j <= i && !dead; j++) {
      const Bar &x = c.v[j];
      dead = dir > 0 ? x.c < level - 0.2 * a : x.c > level + 0.2 * a;
      bool touched = fabs(double((dir > 0 ? x.l : x.h) - level)) <= 0.2 * a;
      bool rejected = dir > 0 ? x.c > level && x.c > x.o : x.c < level && x.c < x.o;
      if (!dead && touched && rejected) {
        if (j < i)
          return s; // already traded on an earlier bar
        s.dir = dir;
        s.stopPrice = dir > 0 ? x.l - 1 : x.h + 1;
        s.targetR = 2;
        s.reason = dir > 0 ? "Broke the 20-bar high, retested it and held" : "Broke the 20-bar low, retested it and held";
        return s;
      }
    }
    return s;
  }
  return s;
}
// Market regime for the hybrid. NoTrade stops entries.
enum Regime { NoTrade, StrongTrend, Retracement, Sideways, FalseBreakout, BreakoutRetested, Unclear };
inline const char *regimeNames[] = {"No trade", "Strong trend", "Trending retracement", "Sideways",
                                    "False breakout", "Breakout and retest", "Unclear"};
inline Regime regime(const Context &c, int i, int spread, int maxSpread, Signal *chosen) {
  if (spread > maxSpread)
    return NoTrade;
  if (!has(c.atr, i) || !has(c.adx, i) || !has(c.ema200, i))
    return Unclear;
  double sum = 0;
  int n = 0;
  for (int k = max(0, i - 100); k < i; k++)
    if (has(c.atr, k))
      sum += c.atr[k], n++;
  if (n && c.atr[i] > 3 * sum / n)
    return NoTrade; // volatility spike
  Signal s;
  if ((s = liquiditySweep(c, i)).dir)
    return *chosen = s, FalseBreakout;
  if ((s = breakoutRetest(c, i)).dir)
    return *chosen = s, BreakoutRetested;
  bool aligned = (c.ema20[i] > c.ema50[i] && c.ema50[i] > c.ema200[i]) ||
                 (c.ema20[i] < c.ema50[i] && c.ema50[i] < c.ema200[i]);
  if (c.adx[i] >= 25 && aligned) {
    *chosen = trendScalping(c, i);
    return StrongTrend;
  }
  if (c.adx[i] >= 20 && aligned) {
    *chosen = emaPullback(c, i);
    return Retracement;
  }
  if (c.adx[i] < 20) {
    *chosen = bollingerReversion(c, i);
    return Sideways;
  }
  return Unclear;
}
// The bar strategies (all but Adaptive Momentum) on completed bar i.
inline Signal signalAt(const Context &c, int strategy, int i, int spread = 0, int maxSpread = 1 << 30) {
  Signal s;
  switch (strategy) {
  case TrendScalping: s = trendScalping(c, i); break;
  case LiquiditySweep: s = liquiditySweep(c, i); break;
  case EmaPullback: s = emaPullback(c, i); break;
  case BollingerReversion: s = bollingerReversion(c, i); break;
  case BreakoutRetest: s = breakoutRetest(c, i); break;
  case HybridAdaptive: {
    Signal chosen;
    Regime r = regime(c, i, spread, maxSpread, &chosen);
    if (r != NoTrade && chosen.dir) {
      s = chosen;
      s.reason = std::string(regimeNames[r]) + ": " + s.reason;
    }
    break;
  }
  default: break;
  }
  if (s.dir && s.strategy < 0)
    s.strategy = strategy;
  return s;
}
constexpr int warmup = 30;

// ------------------------------------------------------------------ ticks
struct Tick {
  long long ms;
  int bid, ask;
};
// Recent quotes for Adaptive Momentum. Units: points and seconds.
struct TickBuffer {
  std::deque<Tick> q;
  static constexpr std::size_t capacity = 500;
  // Duplicate quotes (same time and prices) are dropped; out-of-order ones too.
  void push(long long ms, int bid, int ask) {
    if (bid <= 0 || ask < bid)
      return;
    if (!q.empty() && (ms < q.back().ms || (ms == q.back().ms && bid == q.back().bid && ask == q.back().ask)))
      return;
    q.push_back({ms, bid, ask});
    if (q.size() > capacity)
      q.pop_front();
  }
  static double mid(const Tick &t) { return (t.bid + t.ask) / 2.0; }
  struct Stats {
    bool ok = false;
    double up = 0, down = 0, velocity = 0, acceleration = 0, frequency = 0, baseline = 0, range = 0;
  };
  // Over the last `n` directional changes (unchanged midpoints skipped).
  Stats stats(int n) const {
    Stats s;
    std::vector<int> idx; // tick indices where the midpoint changed, newest first
    for (int k = int(q.size()) - 1; k > 0 && int(idx.size()) < n; k--)
      if (mid(q[k]) != mid(q[k - 1]))
        idx.push_back(k);
    if (int(idx.size()) < n)
      return s;
    int ups = 0;
    for (int k : idx)
      ups += mid(q[k]) > mid(q[k - 1]);
    s.up = double(ups) / n, s.down = 1 - s.up;
    int first = idx.back() - 1, last = int(q.size()) - 1, half = (first + last) / 2;
    double secs = (q[last].ms - q[first].ms) / 1000.0;
    double a = (q[half].ms - q[first].ms) / 1000.0, b = (q[last].ms - q[half].ms) / 1000.0;
    if (secs <= 0 || a <= 0 || b <= 0)
      return s;
    s.velocity = (mid(q[last]) - mid(q[first])) / secs;
    double v1 = (mid(q[half]) - mid(q[first])) / a, v2 = (mid(q[last]) - mid(q[half])) / b;
    s.acceleration = (v2 - v1) / secs;
    s.frequency = (last - first) / secs;
    // Baseline frequency and movement from the ticks before this window.
    if (first > 10) {
      double before = (q[first].ms - q[0].ms) / 1000.0;
      if (before > 0)
        s.baseline = first / before;
      double hi = mid(q[0]), lo = hi;
      for (int k = 0; k <= first; k++)
        hi = max(hi, mid(q[k])), lo = min(lo, mid(q[k]));
      s.range = hi - lo;
    }
    s.ok = true;
    return s;
  }
};
// Adaptive Momentum on the latest quote; emaUp is the completed-M1 EMA 9 > 21.
inline Signal momentumSignal(const TickBuffer &t, const Settings &st, int emaTrend) {
  Signal s;
  auto x = t.stats(st.tickLookback);
  if (!x.ok || x.baseline <= 0 || t.q.empty())
    return s;
  int spread = t.q.back().ask - t.q.back().bid;
  double cost = spread + 2; // spread plus a slippage allowance, points
  // Expected move: the window's velocity (past ticks only) over a typical
  // 15 s hold, the middle of the desired 5-30 s.
  bool moves = fabs(x.velocity) * 15 > cost;
  if (x.up >= st.momentum && x.velocity > 0 && x.acceleration > 0 && x.frequency > x.baseline &&
      emaTrend > 0 && spread <= st.maxSpread && moves)
    s.dir = 1, s.reason = "Tick momentum up";
  else if (x.down >= st.momentum && x.velocity < 0 && x.acceleration < 0 && x.frequency > x.baseline &&
           emaTrend < 0 && spread <= st.maxSpread && moves)
    s.dir = -1, s.reason = "Tick momentum down";
  if (s.dir)
    s.strategy = AdaptiveMomentum, s.stopDistance = st.tickStop, s.targetDistance = st.tickTarget,
    s.holdSeconds = 60;
  return s;
}

// ------------------------------------------------------------------ sizing
// Money in USD cents. lossPerLot: USD cents lost on 0.01 lot over `points`.
using LossPerLot = std::function<long long(long long points)>;
struct Sizing {
  int size = 0;           // hundredths of a lot, 0 = skip
  long long planned = 0;  // USD cents at the stop
  long long budget = 0;
  long long minimumCapital = 0; // equity at which 0.01 lot fits the risk
  std::string why;
};
// Risk budget = equity x risk %, capped by what is left of the daily loss and
// drawdown budgets; size rounds down, never up.
inline Sizing size(const Settings &st, long long equity, long long dayStart, long long peak, long long riskPoints,
                   const LossPerLot &loss, int maxSize = 100) {
  Sizing z;
  const auto &p = profiles[st.profile];
  long long perLot = loss(riskPoints);
  long long budget = llround(equity * p.risk / 100);
  long long dayLeft = llround(dayStart * p.dailyLoss / 100) - (dayStart - equity);
  long long ddLeft = equity - llround(peak * (1 - p.drawdown / 100));
  z.budget = max(0LL, min(budget, min(dayLeft, ddLeft)));
  z.minimumCapital = perLot > 0 ? llround(perLot * 100 / p.risk) : 0;
  if (riskPoints <= 0 || perLot <= 0)
    return z.why = "Invalid stop", z;
  z.size = int(min<long long>(maxSize, z.budget / perLot));
  if (z.size < 1)
    return z.size = 0, z.why = "Minimum lot over budget", z;
  z.planned = perLot * z.size;
  return z;
}

// ------------------------------------------------------------------ backtest
struct Trip {
  int dir, strategy, entryBar, exitBar, entry, exit, size;
  long long cents; // net of spread and slippage
  const char *why; // "TP", "SL", "BE", "Trail", "Time", "End"
};
struct Report {
  std::vector<Trip> fills;
  int trades = 0, wins = 0, bars = 0, lossStreak = 0;
  long long start = 0, net = 0, grossWin = 0, grossLoss = 0, costs = 0, maxDrawdown = 0, minimumCapital = 0;
  double maxDrawdownPct = 0, avgHoldBars = 0;
  std::vector<long long> curve;
  std::map<std::string, int> rejected; // reason -> count
  bool halted = false, needsTicks = false;
  double profitFactor() const { return grossLoss ? double(grossWin) / grossLoss : 0; }
  double winRate() const { return trades ? 100.0 * wins / trades : 0; }
  long long expectancy() const { return trades ? net / trades : 0; }
  // The specification's research gates.
  bool passes() const {
    return trades >= 30 && net > 0 && profitFactor() > 1.5 && maxDrawdownPct < 15 && expectancy() > 0;
  }
};
// Fill model on mid-price bars: entry at the next bar's open plus half the
// spread and `slip` points; longs exit on the bid, shorts on the ask; a bar
// reaching stop and target counts as the stop; stops and time exits pay
// `slip` again; break-even moves the stop to entry after a bar reaches 1R;
// the ATR trail follows the best close by 1 ATR. Equity compounds from
// `startCents`; sizing follows the risk profile.
inline Report backtest(const vector<Bar> &v, const Settings &st, int spread, int slip, long long startCents,
                       const LossPerLot &lossPerLot) {
  Report r;
  r.bars = int(v.size());
  r.start = startCents;
  if (st.strategy == AdaptiveMomentum) {
    r.needsTicks = true; // no tick history in the app: forward-test it live
    return r;
  }
  Context c(v);
  const int half = spread / 2, other = spread - half;
  std::deque<int> entries;
  long long equity = startCents, peak = startCents, dayStart = startCents;
  int day = -1, streak = 0, cooldownBars = (st.cooldown + 59) / 60, nextAllowed = 0;
  long long holdTotal = 0;
  for (int i = warmup; i + 1 < int(v.size());) {
    if (i / 1440 != day)
      day = i / 1440, dayStart = equity, entries.clear();
    Signal s = signalAt(c, st.strategy, i, spread, st.maxSpread);
    if (!s.dir) {
      i++;
      continue;
    }
    auto reject = [&](const std::string &why) {
      r.rejected[why]++;
      i++;
    };
    const auto &p = profiles[st.profile];
    if (spread > st.maxSpread) {
      reject("Spread too wide");
      continue;
    }
    if (i < nextAllowed) {
      reject("Cooldown");
      continue;
    }
    if (int(entries.size()) >= p.dailyEntries) {
      reject("Daily entry limit");
      continue;
    }
    if (dayStart - equity >= llround(dayStart * p.dailyLoss / 100)) {
      r.halted = true;
      reject("Daily loss limit");
      continue;
    }
    if (equity <= llround(peak * (1 - p.drawdown / 100))) {
      r.halted = true;
      reject("Drawdown limit");
      continue;
    }
    int at = i + 1, dir = s.dir;
    int entry = dir > 0 ? v[at].o + other + slip : v[at].o - half - slip;
    int stop = s.stopPrice ? s.stopPrice : entry - dir * s.stopDistance;
    long long risk = (entry - stop) * dir;
    if (risk <= 0) {
      reject("Stop on the wrong side");
      continue;
    }
    const int initialStop = stop;
    int target = s.targetPrice ? s.targetPrice
                 : s.targetR > 0 ? int(entry + dir * llround(risk * s.targetR))
                                 : entry + dir * s.targetDistance;
    if ((target - entry) * dir <= spread + 2 * slip) {
      reject("Reward below costs");
      continue;
    }
    Sizing z = size(st, equity, dayStart, peak, risk + slip, lossPerLot);
    r.minimumCapital = max(r.minimumCapital, z.minimumCapital);
    if (!z.size) {
      reject(z.why);
      continue;
    }
    entries.push_back(at);
    int holdBars = max(1, ((s.holdSeconds ? s.holdSeconds : st.maxHold) + 59) / 60);
    Trip f{dir, s.strategy, at, at, entry, 0, z.size, 0, "End"};
    int best = entry;
    bool atEntry = false;
    for (int j = at; j < int(v.size()); j++) {
      int lo = dir > 0 ? v[j].l - half : v[j].l + other;
      int hi = dir > 0 ? v[j].h - half : v[j].h + other;
      int close = dir > 0 ? v[j].c - half : v[j].c + other;
      f.exitBar = j;
      if (dir > 0 ? lo <= stop : hi >= stop) {
        f.exit = stop - dir * slip, f.why = atEntry ? "BE" : stop != initialStop ? "Trail" : "SL";
        break;
      }
      if (dir > 0 ? hi >= target : lo <= target) {
        f.exit = target, f.why = "TP";
        break;
      }
      if (j - at + 1 >= holdBars) {
        f.exit = close - dir * slip, f.why = "Time";
        break;
      }
      f.exit = close;
      // Management for the next bar, from this bar's prices only.
      if (st.breakEven && !atEntry && ((dir > 0 ? hi : lo) - entry) * dir >= risk)
        stop = entry, atEntry = true;
      best = dir > 0 ? max(best, close) : min(best, close);
      if (st.trailing && has(c.atr, j)) {
        int trail = int(best - dir * c.atr[j]);
        if ((trail - stop) * dir > 0)
          stop = trail, atEntry = false;
      }
    }
    f.cents = lossPerLot(1LL * (f.exit - entry) * dir) * f.size; // lossPerLot is linear in points
    r.costs += lossPerLot(spread + 2LL * slip) * f.size;
    r.fills.push_back(f);
    r.trades++;
    holdTotal += f.exitBar - f.entryBar + 1;
    if (f.cents > 0)
      r.wins++, r.grossWin += f.cents, streak = 0;
    else
      r.grossLoss -= f.cents, r.lossStreak = max(r.lossStreak, ++streak);
    equity += f.cents;
    r.net = equity - startCents;
    r.curve.push_back(r.net);
    peak = max(peak, equity);
    if (peak - equity > r.maxDrawdown)
      r.maxDrawdown = peak - equity, r.maxDrawdownPct = 100.0 * (peak - equity) / max(1LL, peak);
    nextAllowed = f.exitBar + 1 + cooldownBars;
    i = f.exitBar + 1;
  }
  r.avgHoldBars = r.trades ? double(holdTotal) / r.trades : 0;
  return r;
}

// ------------------------------------------------------------------ live
struct Position {
  std::string id;
  int dir = 0;
  long long openMs = 0;
  int entry = 0, stop = 0, target = 0; // points; 0 when unknown
};
// Where the EA trades: the practice simulator or a broker demo account.
struct Venue {
  virtual ~Venue() = default;
  virtual bool ready() = 0; // can send an order, change or close now
  virtual void quote(int symbol, int &bid, int &ask) = 0;
  virtual const vector<Bar> &closedBars(int symbol) = 0;
  virtual long long barClock(int symbol) = 0; // changes when a bar closes; -1 none
  virtual long long nowMs() = 0;
  virtual long long equity() = 0; // USD cents (account currency)
  virtual long long lossPerLot(int symbol, long long points) = 0; // USD cents for 0.01 lot
  virtual std::vector<Position> positions(int symbol) = 0;       // the EA's own
  virtual bool open(int symbol, int dir, int size, int stop, int target, std::string &why) = 0;
  virtual bool moveStop(const Position &p, int stop, std::string &why) = 0;
  virtual bool close(const Position &p, std::string &why) = 0;
};
// Trades one action per tick. Stopping closes the EA's positions one at a
// time. Limits persist for the day; a halt lasts until the next UTC day.
struct Runner {
  Settings s;
  bool running = false, closing = false;
  long long lastBar = -1, day = -1, dayStart = 0, peak = 0, lastExitMs = -1;
  int entries = 0, exits = 0, todayEntries = 0;
  std::string status = "Stopped", last;
  std::vector<std::string> asked; // closes sent, the venue may still list them
  struct Plan {
    std::string id;
    int strategy, entry, risk;
    long long holdMs;
    bool atEntry = false;
    int best = 0;
  };
  std::vector<Plan> plans;
  TickBuffer ticks;
  std::map<std::string, int> rejected;
  void start(Venue &v) {
    clampSettings(s);
    running = true, closing = false;
    lastBar = v.barClock(s.symbol);
    entries = exits = todayEntries = 0;
    asked.clear(), plans.clear(), rejected.clear();
    ticks = TickBuffer{};
    day = -1, peak = v.equity(), lastExitMs = -1;
    status = "Watching";
    last.clear();
  }
  void stop(const char *why = "Stopped") {
    running = false, closing = true;
    status = why;
  }
  std::vector<Position> live(Venue &v) {
    auto all = v.positions(s.symbol);
    std::vector<std::string> still;
    std::vector<Position> out;
    for (auto &p : all) {
      bool pending = false;
      for (auto &id : asked)
        pending |= id == p.id;
      (pending ? still.push_back(p.id) : out.push_back(p));
    }
    asked = still;
    return out;
  }
  bool closeOne(Venue &v, const Position &p, std::string &why) {
    if (!v.ready() || !v.close(p, why))
      return false;
    asked.push_back(p.id);
    exits++;
    lastExitMs = v.nowMs();
    return true;
  }
  Plan *planFor(const std::string &id) {
    for (auto &p : plans)
      if (p.id == id)
        return &p;
    return nullptr;
  }
  void note(const std::string &why) {
    rejected[why]++;
    last = "Skipped: " + why;
  }
  void tick(Venue &v) {
    long long now = v.nowMs();
    int bid = 0, ask = 0;
    v.quote(s.symbol, bid, ask);
    ticks.push(now, bid, ask);
    if (closing) {
      auto open = live(v);
      if (open.empty()) {
        if (asked.empty())
          closing = false;
        return;
      }
      std::string why;
      if (closeOne(v, open.front(), why))
        last = "Closed " + open.front().id;
      else if (!why.empty())
        last = why;
      return;
    }
    if (!running)
      return;
    adopt(v);
    const auto &p = profiles[s.profile];
    long long equity = v.equity();
    long long today = now / 86400000;
    if (today != day)
      day = today, dayStart = equity, todayEntries = 0;
    peak = max(peak, equity);
    if (dayStart - equity >= llround(dayStart * p.dailyLoss / 100))
      return stop("Halted: daily loss limit");
    if (equity <= llround(peak * (1 - p.drawdown / 100)))
      return stop("Halted: drawdown limit");
    // Manage what is open: time exits, early momentum exits, break-even, trail.
    auto open = live(v);
    plans.erase(std::remove_if(plans.begin(), plans.end(),
                               [&](const Plan &pl) {
                                 if (pl.id.empty())
                                   return false;
                                 for (auto &pos : open)
                                   if (pos.id == pl.id)
                                     return false;
                                 return true;
                               }),
                plans.end());
    for (auto &pos : open) {
      Plan *pl = planFor(pos.id);
      long long held = now - pos.openMs;
      long long holdMs = pl ? pl->holdMs : s.maxHold * 1000LL;
      std::string why;
      if (held >= holdMs) {
        if (closeOne(v, pos, why))
          last = "Time exit " + pos.id;
        return;
      }
      if (pl && pl->strategy == AdaptiveMomentum && held >= 3000) {
        auto x = ticks.stats(s.tickLookback);
        bool fading = x.ok && (pos.dir > 0 ? x.up < 0.5 || x.velocity <= 0 : x.down < 0.5 || x.velocity >= 0);
        if (fading) {
          if (closeOne(v, pos, why))
            last = "Momentum faded " + pos.id;
          return;
        }
      }
      if (!pl || !bid)
        continue;
      int mark = pos.dir > 0 ? bid : ask; // where it would close
      pl->best = pl->best ? (pos.dir > 0 ? max(pl->best, mark) : min(pl->best, mark)) : mark;
      if (s.breakEven && !pl->atEntry && (mark - pl->entry) * pos.dir >= pl->risk && v.ready()) {
        if (v.moveStop(pos, pl->entry, why))
          pl->atEntry = true, last = "Break-even on " + pos.id;
        return;
      }
      if (s.trailing && pos.stop) {
        const auto &bars = v.closedBars(s.symbol);
        Context c(bars);
        int i = int(bars.size()) - 1;
        if (i >= 0 && has(c.atr, i)) {
          int trail = int(pl->best - pos.dir * c.atr[i]);
          // Move only for a real improvement (a quarter ATR), to spare requests.
          if ((trail - pos.stop) * pos.dir > 0.25 * c.atr[i] && v.ready() && v.moveStop(pos, trail, why)) {
            last = "Trailing stop on " + pos.id;
            return;
          }
        }
      }
    }
    // New entries.
    Signal sig;
    long long clock = v.barClock(s.symbol);
    bool newBar = clock >= 0 && clock != lastBar;
    if (newBar)
      lastBar = clock;
    const auto &bars = v.closedBars(s.symbol);
    if (s.strategy == AdaptiveMomentum || s.strategy == HybridAdaptive) {
      // Completed-M1 EMA 9 vs 21 confirms the tick direction.
      int trend = 0;
      if (bars.size() > 30) {
        auto c9 = ind::ema(ind::closes(bars), 9), c21 = ind::ema(ind::closes(bars), 21);
        int i = int(bars.size()) - 1;
        trend = c9[i] > c21[i] ? 1 : c9[i] < c21[i] ? -1 : 0;
      }
      sig = momentumSignal(ticks, s, trend);
      if (sig.dir && s.strategy == HybridAdaptive)
        sig.reason = "Rapid directional movement: " + sig.reason;
    }
    if (!sig.dir && s.strategy != AdaptiveMomentum && newBar && bars.size() > size_t(warmup)) {
      Context c(bars);
      sig = signalAt(c, s.strategy, int(bars.size()) - 1, ask - bid, s.maxSpread);
    }
    if (clock < 0 && s.strategy != AdaptiveMomentum)
      status = "Waiting for bars";
    else
      status = "Watching";
    if (!sig.dir)
      return;
    if (!bid || !ask)
      return note("No price");
    if (ask - bid > s.maxSpread)
      return note("Spread too wide");
    if (int(open.size() + asked.size()) >= Settings::maxOpen)
      return note("Position already open");
    if (lastExitMs >= 0 && now - lastExitMs < s.cooldown * 1000LL)
      return note("Cooldown");
    if (todayEntries >= p.dailyEntries)
      return note("Daily entry limit");
    if (!v.ready())
      return note("Busy");
    int entry = sig.dir > 0 ? ask : bid;
    int stopPx = sig.stopPrice ? sig.stopPrice : entry - sig.dir * sig.stopDistance;
    long long risk = 1LL * (entry - stopPx) * sig.dir;
    if (risk <= 0)
      return note("Stop on the wrong side");
    int target = sig.targetPrice ? sig.targetPrice
                 : sig.targetR > 0 ? int(entry + sig.dir * llround(risk * sig.targetR))
                                   : entry + sig.dir * sig.targetDistance;
    if (1LL * (target - entry) * sig.dir <= ask - bid + 2)
      return note("Reward below costs");
    Sizing z = size(s, equity, dayStart, peak, risk + 2,
                    [&](long long pts) { return v.lossPerLot(s.symbol, pts); });
    if (!z.size)
      return note(z.why + " (needs " + std::to_string(z.minimumCapital / 100) + " to risk " +
                  std::to_string(p.risk).substr(0, 3) + "%)");
    std::string why;
    if (v.open(s.symbol, sig.dir, z.size, stopPx, target, why)) {
      entries++, todayEntries++;
      long long hold = (sig.holdSeconds ? sig.holdSeconds : s.maxHold) * 1000LL;
      plans.push_back({"", sig.strategy, entry, int(risk), hold, false, 0});
      pendingPlan = true;
      last = std::string(sig.dir > 0 ? "Bought " : "Sold ") + std::to_string(z.size) + "/100 lot: " + sig.reason;
    } else
      last = "Refused: " + why;
  }
  // The venue reports the new position's ID later; the newest plan without
  // one takes the first unplanned position.
  bool pendingPlan = false;
  void adopt(Venue &v) {
    if (!pendingPlan)
      return;
    for (auto &pos : v.positions(s.symbol))
      if (!planFor(pos.id))
        for (auto &pl : plans)
          if (pl.id.empty()) {
            pl.id = pos.id;
            if (pos.entry)
              pl.risk = max(1, pl.risk + (pos.entry - pl.entry) * pos.dir), pl.entry = pos.entry;
            pendingPlan = false;
            return;
          }
  }
};
} // namespace ea
