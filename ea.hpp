#pragma once
// Expert advisor: minute-scale scalping strategies, a backtester that charges
// the spread and slippage, and the safety limits the live runner obeys.
//
// Everything works on closed M1 bars of mid prices (integers in 1e-5). A
// signal on bar i is acted on at the open of bar i + 1, never on the bar that
// produced it. Results are in cents of USD through the caller's conversion.
#include "analysis.hpp"
#include <deque>
#include <functional>
#include <string>
#include <vector>
namespace ea {
enum Strategy { Breakout, Reversion, Momentum, StrategyCount };
inline const char *strategyNames[] = {"Range breakout", "Mean reversion", "EMA momentum"};
inline const char *strategyHelp[] = {
    "Trades a strong close beyond the last 15 bars' range",
    "Fades 1.5 ATR stretches from EMA 20 at RSI extremes",
    "Follows EMA 5 crossing EMA 20 on a strong bar"};
struct Settings {
  int strategy = Breakout, symbol = 0;
  int size = 1;           // 0.01 lots
  int stop = 80, target = 120; // points (1e-5)
  int maxHold = 10;       // minutes (M1 bars) before the trade is closed at market
  int maxSpread = 20;     // points; no new trades above it
  int tradesPerHour = 6;
  int dailyLoss = 2000;   // cents; the EA halts when today's loss reaches it
  static constexpr int maxOpen = 1; // one position at a time
};
// Keeps every setting inside the range the UI offers.
inline void clampSettings(Settings &s) {
  s.strategy = (s.strategy % StrategyCount + StrategyCount) % StrategyCount;
  s.symbol = (s.symbol % symbolCount + symbolCount) % symbolCount;
  s.size = clamp(s.size, 1, 100);
  s.stop = clamp(s.stop, 20, 1000);
  s.target = clamp(s.target, 20, 2000);
  s.maxHold = clamp(s.maxHold, 1, 120);
  s.maxSpread = clamp(s.maxSpread, 5, 100);
  s.tradesPerHour = clamp(s.tradesPerHour, 1, 30);
  s.dailyLoss = clamp(s.dailyLoss, 500, 100000);
}

// Indicators for a whole series, computed once.
struct Context {
  const vector<Bar> &v;
  ind::Series ema5, ema20, rsi14, atr14;
  explicit Context(const vector<Bar> &bars)
      : v(bars), ema5(ind::ema(ind::closes(bars), 5)), ema20(ind::ema(ind::closes(bars), 20)),
        rsi14(ind::rsi(bars, 14)), atr14(ind::atr(bars, 14)) {}
};
constexpr int warmup = 30; // bars before any signal
// +1 buy, -1 sell, 0 nothing, judged on closed bar i using bars 0..i only.
inline int signalAt(const Context &c, int strategy, int i) {
  const auto &v = c.v;
  if (i < warmup || i >= int(v.size()))
    return 0;
  double atr = c.atr14[i];
  if (!ind::has(atr) || atr <= 0)
    return 0;
  const Bar &b = v[i];
  switch (strategy) {
  case Breakout: {
    int hi = v[i - 15].h, lo = v[i - 15].l;
    for (int k = i - 14; k < i; k++)
      hi = max(hi, v[k].h), lo = min(lo, v[k].l);
    double body = b.c - b.o;
    if (b.c > hi && body > 0.5 * atr)
      return 1;
    if (b.c < lo && -body > 0.5 * atr)
      return -1;
    return 0;
  }
  case Reversion: {
    double mid = c.ema20[i], r = c.rsi14[i];
    if (!ind::has(mid) || !ind::has(r))
      return 0;
    if (b.c < mid - 1.5 * atr && r < 30)
      return 1;
    if (b.c > mid + 1.5 * atr && r > 70)
      return -1;
    return 0;
  }
  case Momentum: {
    double f0 = c.ema5[i - 1], s0 = c.ema20[i - 1], f1 = c.ema5[i], s1 = c.ema20[i];
    if (!ind::has(f0) || !ind::has(s0) || !ind::has(f1) || !ind::has(s1))
      return 0;
    double body = b.c - b.o;
    if (f0 <= s0 && f1 > s1 && body > 0.3 * atr)
      return 1;
    if (f0 >= s0 && f1 < s1 && -body > 0.3 * atr)
      return -1;
    return 0;
  }
  }
  return 0;
}

// ------------------------------------------------------------------ backtest
struct Trip {
  int dir, entryBar, exitBar, entry, exit;
  long long cents; // net of spread and slippage
  const char *why; // "TP", "SL", "Time", "End"
};
struct Report {
  std::vector<Trip> fills;
  int trades = 0, wins = 0, bars = 0;
  long long net = 0, grossWin = 0, grossLoss = 0, costs = 0, maxDrawdown = 0;
  std::vector<long long> curve; // cumulative cents after each trade
  bool halted = false;          // a daily loss limit stopped trading on some day
  double profitFactor() const { return grossLoss ? double(grossWin) / grossLoss : 0; }
  double winRate() const { return trades ? 100.0 * wins / trades : 0; }
};
using ToUsd = std::function<long long(long long)>; // quote-currency cents -> USD cents
// Fill model, all against mid-price bars:
//  - entry at the next bar's open, paying half the spread plus `slip` points;
//  - long positions exit on the bid (mid - half spread), shorts on the ask;
//  - if a bar reaches both the stop and the target, the stop is assumed first;
//  - a stop exit pays `slip` again; a timed exit is at the bar's close;
//  - one position at a time; at most tradesPerHour entries in any 60 bars;
//  - a day (1440 bars) stops trading once its closed loss reaches dailyLoss.
inline Report backtest(const vector<Bar> &v, const Settings &s, int spread, int slip,
                       const ToUsd &usd) {
  Report r;
  r.bars = int(v.size());
  Context c(v);
  const int half = spread / 2, other = spread - half; // ask = mid + other, bid = mid - half
  std::deque<int> entries;
  long long peak = 0, run = 0, dayLoss = 0;
  int day = -1;
  auto cents = [&](long long points) { return usd(points * s.size); };
  for (int i = warmup; i + 1 < int(v.size());) {
    if (i / 1440 != day)
      day = i / 1440, dayLoss = 0;
    while (!entries.empty() && entries.front() <= i + 1 - 60)
      entries.pop_front();
    int dir = signalAt(c, s.strategy, i);
    if (!dir || int(entries.size()) >= s.tradesPerHour || dayLoss >= s.dailyLoss ||
        spread > s.maxSpread) {
      if (dayLoss >= s.dailyLoss)
        r.halted = true;
      i++;
      continue;
    }
    int at = i + 1;
    entries.push_back(at);
    int entry = dir > 0 ? v[at].o + other + slip : v[at].o - half - slip;
    int sl = entry - dir * s.stop, tp = entry + dir * s.target;
    Trip f{dir, at, at, entry, 0, 0, "End"};
    for (int j = at; j < int(v.size()); j++) {
      // The side the position closes on: bid for longs, ask for shorts.
      int lo = dir > 0 ? v[j].l - half : v[j].l + other;
      int hi = dir > 0 ? v[j].h - half : v[j].h + other;
      int close = dir > 0 ? v[j].c - half : v[j].c + other;
      bool stopHit = dir > 0 ? lo <= sl : hi >= sl;
      bool targetHit = dir > 0 ? hi >= tp : lo <= tp;
      f.exitBar = j;
      if (stopHit) {
        f.exit = sl - dir * slip, f.why = "SL";
        break;
      }
      if (targetHit) {
        f.exit = tp, f.why = "TP";
        break;
      }
      if (j - at + 1 >= s.maxHold) {
        f.exit = close - dir * slip, f.why = "Time";
        break;
      }
      f.exit = close;
    }
    f.cents = cents(1LL * (f.exit - entry) * dir);
    r.costs += cents(spread + 2LL * slip);
    r.fills.push_back(f);
    r.trades++;
    if (f.cents > 0)
      r.wins++, r.grossWin += f.cents;
    else
      r.grossLoss -= f.cents;
    run += f.cents;
    r.net = run;
    r.curve.push_back(run);
    peak = max(peak, run);
    r.maxDrawdown = max(r.maxDrawdown, peak - run);
    if (f.cents < 0)
      dayLoss -= f.cents;
    i = f.exitBar + 1; // the next signal comes from a bar after the exit
  }
  return r;
}

// ------------------------------------------------------------------ live limits
// Checked before every live entry. Times are minutes on the venue's clock.
struct Limits {
  std::deque<long long> entries;
  long long day = -1, dayStartEquity = 0;
  bool halted = false;
  std::string reason;
  // Call every tick: tracks the day's starting equity and the loss limit.
  void watch(const Settings &s, long long minute, long long equity) {
    long long today = minute / 1440;
    if (today != day) {
      day = today, dayStartEquity = equity;
      if (halted && reason.find("Daily") == 0)
        halted = false, reason.clear(); // a new day may trade again
    }
    if (!halted && dayStartEquity - equity >= s.dailyLoss)
      halted = true, reason = "Daily loss limit reached";
  }
  // Empty when an entry is allowed, else why not.
  std::string check(const Settings &s, long long minute, int open, int spread, bool havePrice) {
    while (!entries.empty() && entries.front() <= minute - 60)
      entries.pop_front();
    if (halted)
      return reason;
    if (!havePrice)
      return "No price";
    if (spread > s.maxSpread)
      return "Spread too wide";
    if (open >= Settings::maxOpen)
      return "Position already open";
    if (int(entries.size()) >= s.tradesPerHour)
      return "Hourly trade limit";
    return "";
  }
  void entered(long long minute) { entries.push_back(minute); }
};

// ------------------------------------------------------------------ live runner
struct Position {
  std::string id;
  int dir = 0;
  long long openMinute = 0;
};
// Where the EA trades: the practice simulator or an OANDA practice account.
struct Venue {
  virtual ~Venue() = default;
  virtual bool ready() = 0; // can send an order or close now
  virtual void quote(int symbol, int &bid, int &ask) = 0;
  virtual const vector<Bar> &closedBars(int symbol) = 0; // closed M1 bars only
  virtual long long barClock(int symbol) = 0; // changes when a bar closes; -1 none
  virtual long long minute() = 0;
  virtual long long equity() = 0; // cents
  virtual std::vector<Position> positions(int symbol) = 0; // the EA's own
  virtual bool open(const Settings &s, int dir, std::string &why) = 0;
  virtual bool close(const Position &p, std::string &why) = 0;
};
// Trades on each newly closed bar, one action per tick. Stopping closes the
// EA's positions one at a time before it reports Stopped.
struct Runner {
  Settings s;
  Limits limits;
  bool running = false, closing = false;
  long long lastBar = -1;
  int entries = 0, exits = 0;
  std::string status = "Stopped", last;
  std::vector<std::string> asked; // closes sent; the venue may still list them for a moment
  // The EA's positions, minus those it has already asked to close.
  std::vector<Position> live(Venue &v) {
    auto all = v.positions(s.symbol);
    std::vector<std::string> still;
    std::vector<Position> out;
    for (auto &p : all) {
      bool pending = false;
      for (auto &id : asked)
        pending |= id == p.id;
      if (pending)
        still.push_back(p.id);
      else
        out.push_back(p);
    }
    asked = still; // forget closes the venue has confirmed
    return out;
  }
  bool closeOne(Venue &v, const Position &p, std::string &why) {
    if (!v.ready() || !v.close(p, why))
      return false;
    asked.push_back(p.id);
    exits++;
    return true;
  }
  void start(Venue &v) {
    clampSettings(s);
    limits = Limits{};
    running = true, closing = false;
    lastBar = v.barClock(s.symbol); // trade on the next bar, not one already seen
    entries = exits = 0;
    asked.clear();
    status = "Watching";
    last.clear();
  }
  // Stop trading and close what the EA holds (the kill switch).
  void stop(const char *why = "Stopped") {
    running = false;
    closing = true;
    status = why;
  }
  void tick(Venue &v) {
    if (closing) {
      auto open = live(v);
      if (open.empty()) {
        if (asked.empty())
          closing = false; // everything confirmed closed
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
    long long now = v.minute();
    limits.watch(s, now, v.equity());
    if (limits.halted) {
      stop("Halted: daily loss limit");
      return;
    }
    auto open = live(v);
    for (auto &p : open)
      if (now - p.openMinute >= s.maxHold) {
        std::string why;
        if (closeOne(v, p, why))
          last = "Time exit " + p.id;
        return;
      }
    open.resize(open.size() + asked.size()); // a closing position still counts as open
    long long clock = v.barClock(s.symbol);
    if (clock < 0) {
      status = "Waiting for bars";
      return;
    }
    if (clock == lastBar)
      return;
    lastBar = clock;
    const auto &bars = v.closedBars(s.symbol);
    Context c(bars);
    int dir = signalAt(c, s.strategy, int(bars.size()) - 1);
    status = "Watching";
    if (!dir)
      return;
    int bid = 0, ask = 0;
    v.quote(s.symbol, bid, ask);
    std::string why = limits.check(s, now, int(open.size()), ask - bid, bid > 0 && ask > 0);
    const char *side = dir > 0 ? "buy" : "sell";
    if (why.empty() && !v.ready())
      why = "Busy";
    if (!why.empty()) {
      last = std::string("Skipped ") + side + ": " + why;
      return;
    }
    if (v.open(s, dir, why)) {
      limits.entered(now);
      entries++;
      last = std::string(dir > 0 ? "Bought " : "Sold ") +
             (dir > 0 ? std::to_string(ask / 1e5).substr(0, 7) : std::to_string(bid / 1e5).substr(0, 7));
    } else
      last = std::string("Refused ") + side + ": " + why;
  }
};
} // namespace ea
