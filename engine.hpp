#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
using namespace std;
constexpr int symbolCount = 12, maxMarks = 8;
// How profit in a symbol's quote currency converts to USD: already USD, base
// currency is USD (divide by the price), GBP via GBPUSD, JPY via USDJPY.
enum class Quote { Usd, BaseUsd, Gbp, Jpy };
// Prices are integers in the symbol's points: 10^-digits of a price unit
// (1e-5 for EURUSD, 1e-3 for USDJPY, 1e-2 for gold and the Nasdaq).
struct Spec {
  const char *name, *label;
  int digits;
  long long lotUnits; // contract size of one lot
  Quote quote;
  int baseVia;        // crosses: the XXXUSD symbol that prices the base currency
  int start, spread, volatility; // simulator: first price, spread, largest tick (points)
};
constexpr int EURUSD = 0, GBPUSD = 1, USDJPY = 6;
// The first six keep their 0.4-0.8 indices so saves and settings still match.
constexpr Spec specs[symbolCount] = {
    {"EURUSD", "EUR/USD", 5, 100000, Quote::Usd, -1, 108000, 10, 15},
    {"GBPUSD", "GBP/USD", 5, 100000, Quote::Usd, -1, 127000, 15, 15},
    {"AUDUSD", "AUD/USD", 5, 100000, Quote::Usd, -1, 66500, 12, 15},
    {"USDCAD", "USD/CAD", 5, 100000, Quote::BaseUsd, -1, 136500, 18, 15},
    {"USDCHF", "USD/CHF", 5, 100000, Quote::BaseUsd, -1, 88500, 16, 15},
    {"EURGBP", "EUR/GBP", 5, 100000, Quote::Gbp, EURUSD, 85200, 14, 15},
    {"USDJPY", "USD/JPY", 3, 100000, Quote::BaseUsd, -1, 150500, 12, 15},
    {"NZDUSD", "NZD/USD", 5, 100000, Quote::Usd, -1, 59500, 15, 12},
    {"EURJPY", "EUR/JPY", 3, 100000, Quote::Jpy, EURUSD, 162500, 18, 18},
    {"GBPJPY", "GBP/JPY", 3, 100000, Quote::Jpy, GBPUSD, 191000, 25, 25},
    {"XAUUSD", "Gold", 2, 100, Quote::Usd, -1, 265000, 30, 40},
    {"NAS100", "Nasdaq 100", 2, 1, Quote::Usd, -1, 2100000, 150, 300}};
constexpr const char *names[symbolCount] = {
    specs[0].name, specs[1].name, specs[2].name, specs[3].name, specs[4].name, specs[5].name,
    specs[6].name, specs[7].name, specs[8].name, specs[9].name, specs[10].name, specs[11].name};
constexpr long long pow10(int n) { return n <= 0 ? 1 : 10 * pow10(n - 1); }
constexpr const char *types[] = {"Buy",        "Sell",     "Buy Limit",
                                 "Sell Limit", "Buy Stop", "Sell Stop"};
constexpr int frames[] = {1, 5, 15, 30, 60, 240, 1440, 10080, 43200};
constexpr const char *periods[] = {"M1", "M5", "M15", "M30", "H1",
                                   "H4", "D1", "W1",  "MN30"};
struct Bar {
  int o, h, l, c;
};
// Quote-currency cents to USD cents, given each symbol's current bid. Used by
// the simulator and, with broker prices, by the EA's position sizing.
template <class BidOf> long long quoteToUsd(int symbol, long long cents, BidOf bid) {
  switch (specs[symbol].quote) {
  case Quote::BaseUsd:
    return cents * pow10(specs[symbol].digits) / max(1, bid(symbol));
  case Quote::Gbp:
    return cents * bid(GBPUSD) / 100000;
  case Quote::Jpy:
    return cents * 1000 / max(1, bid(USDJPY));
  default:
    return cents;
  }
}
struct Market {
  int bid = 0, spread = 0, volatility = 15, low = 0, high = 0;
  unsigned seed = 0;
  array<vector<Bar>, 9> candles;
  Market() = default;
  Market(const Spec &s, unsigned rng)
      : bid(s.start), spread(s.spread), volatility(s.volatility), low(s.start / 2),
        high(s.start * 2), seed(rng) {}
  int ask() const { return bid + spread; }
  void tick(int t) {
    seed = 1664525u * seed + 1013904223u;
    int old = bid;
    bid = clamp(bid + int(seed >> 16) % (2 * volatility + 1) - volatility, low, high);
    for (int i = 0; i < 9; i++) {
      auto &v = candles[i];
      if (v.empty() || t % frames[i] == 0) {
        if (v.size() >= 512)
          v.erase(v.begin(), v.begin() + 128);
        v.push_back({old, old, old, old});
      }
      auto &b = v.back();
      b.h = max(b.h, bid);
      b.l = min(b.l, bid);
      b.c = bid;
    }
  }
};
struct Order {
  int symbol = 0, type = 0, size = 1, distance = 50, sl = 100, tp = 200;
  int closed = 0, expiry = 0, trail = 0, peak = 0;
  int entry = 0, id = 0;
  bool buy() const { return type % 2 == 0; }
  bool pending() const { return type >= 2; }
  int sign() const { return buy() ? 1 : -1; }
  int stop() const { return entry - sign() * sl; }
  int target() const { return entry + sign() * tp; }
};
struct Fill {
  Order order;
  int price;
  long long cents;
  const char *reason;
};
struct Book {
  vector<Order> orders;
  vector<Fill> history;
  long long balance = 1000000;
  long long deposit = 1000000; // balance at the last reset
  long long realized = 0;      // every closed P/L since the reset (history keeps 100)
  int leverage = 100;
};
struct Mark {
  int tool = 0, a = 0, b = 0, p = 0, q = 0;
};
struct Engine {
  Mark marks[symbolCount][9][maxMarks]{};
  array<Market, symbolCount> market;
  Engine() {
    const unsigned seeds[symbolCount] = {29, 61, 91, 113, 131, 151, 173, 197, 211, 229, 241, 263};
    for (int i = 0; i < symbolCount; i++)
      market[i] = Market(specs[i], seeds[i]);
  }
  Book books[2];
  int account = 0, t = 0, nextId = 1;
  Book &book() { return books[account]; }
  // Starts a practice account over with a new balance and leverage.
  void reset(int which, long long cents, int leverage) {
    Book fresh;
    fresh.balance = fresh.deposit = max(500LL, cents);
    fresh.leverage = clamp(leverage, 1, 1000);
    books[which] = fresh;
  }
  int quote(const Order &o, bool opening) const {
    auto &m = market[o.symbol];
    return o.buy() == opening ? m.ask() : m.bid;
  }
  int requested(const Order &o) const {
    return quote(o, true) +
           (o.pending() ? (o.type >= 4 ? 1 : -1) * o.sign() * o.distance : 0);
  }
  // Converts an amount in the symbol's quote currency (cents) to USD cents.
  long long toUsd(int symbol, long long cents) const {
    return quoteToUsd(symbol, cents, [this](int s) { return market[s].bid; });
  }
  // Quote-currency cents for `points` of movement on `size` hundredths of a lot.
  static long long quoteCents(int symbol, long long points, long long size) {
    return points * size * specs[symbol].lotUnits / pow10(specs[symbol].digits);
  }
  // USD value of one unit of the base (one ounce, one index contract).
  double usdPerUnit(int symbol) const {
    const Spec &s = specs[symbol];
    switch (s.quote) {
    case Quote::BaseUsd:
      return 1;
    case Quote::Gbp:
    case Quote::Jpy:
      return market[s.baseVia].bid / 1e5;
    default:
      return market[symbol].bid / double(pow10(s.digits));
    }
  }
  long long profit(const Order &o) const {
    return o.pending() ? 0
                       : toUsd(o.symbol, quoteCents(o.symbol, quote(o, false) - o.entry,
                                                    1LL * o.sign() * o.size));
  }
  // Margin in USD cents at the book's leverage.
  long long margin(const Order &o, int leverage = 100) const {
    return llround(o.size * specs[o.symbol].lotUnits * usdPerUnit(o.symbol) / max(1, leverage));
  }
  long long equity(const Book &b) const {
    long long e = b.balance;
    for (auto &o : b.orders)
      e += profit(o);
    return e;
  }
  long long used(const Book &b) const {
    long long u = 0;
    for (auto &o : b.orders)
      if (!o.pending())
        u += margin(o, b.leverage);
    return u;
  }
  bool place(Order o) {
    auto &b = book();
    if (o.symbol < 0 || o.symbol >= symbolCount || o.type < 0 || o.type > 5 ||
        o.size < 1 || o.size > 100 || o.distance < 20 || o.distance > 5000 ||
        o.sl < 0 || o.tp < 0 || o.sl > 5000 || o.tp > 5000 ||
        (o.sl && o.sl <= market[o.symbol].spread) || b.orders.size() >= 32)
      return false;
    o.entry = requested(o);
    if (!o.pending() && equity(b) - used(b) + profit(o) < margin(o, b.leverage))
      return false;
    o.id = nextId++;
    if (o.expiry)
      o.expiry += t;
    b.orders.push_back(o);
    return true;
  }
  void close(Book &b, int i, int size, const char *why) {
    if (i < 0 || i >= int(b.orders.size()))
      return;
    auto &o = b.orders[i];
    if (size < 1 || size > o.size || (o.pending() && size != o.size))
      return;
    Order part = o;
    part.size = size;
    part.closed = t;
    auto gain = profit(part);
    b.balance += gain;
    b.realized += gain;
    if (b.history.size() >= 100)
      b.history.erase(b.history.begin());
    b.history.push_back({part, o.pending() ? 0 : quote(o, false), gain, why});
    o.size -= size;
    if (!o.size)
      b.orders.erase(b.orders.begin() + i);
  }
  bool edit(int i, int sl, int tp) {
    auto &v = book().orders;
    // A negative stop distance locks in profit (break-even and trailing).
    if (i < 0 || i >= int(v.size()) || sl < -5000 || tp < 0 || sl > 5000 ||
        tp > 5000)
      return false;
    auto &o = v[i];
    int delta = o.pending() ? -market[o.symbol].spread
                            : (quote(o, false) - o.entry) * o.sign();
    if ((sl && delta <= -sl) || (tp && delta >= tp))
      return false;
    o.sl = sl;
    o.tp = tp;
    return true;
  }
  void settle() {
    for (auto &b : books)
      for (int i = int(b.orders.size()) - 1; i >= 0; i--) {
        auto &o = b.orders[i];
        if (o.pending()) {
          if (o.expiry && t >= o.expiry) {
            close(b, i, o.size, "Expired");
            continue;
          }
          int d = (quote(o, true) - o.entry) * o.sign();
          if (o.type >= 4 ? d < 0 : d > 0)
            continue;
          Order fill = o;
          fill.type %= 2;
          fill.entry = quote(fill, true);
          if (equity(b) - used(b) + profit(fill) < margin(fill, b.leverage)) {
            close(b, i, o.size, "Margin");
            continue;
          }
          o = fill;
        }
        int delta = (quote(o, false) - o.entry) * o.sign();
        o.peak = max(o.peak, delta);
        if (o.trail && o.peak >= o.trail && delta <= o.peak - o.trail)
          close(b, i, o.size, "Trail");
        else if (o.sl && delta <= -o.sl)
          close(b, i, o.size, "SL");
        else if (o.tp && delta >= o.tp)
          close(b, i, o.size, "TP");
      }
  }
  void closeAll() { closeWhere(All); }
  enum Scope { All, Winners, Losers, Symbol };
  // Closes or cancels matching orders in the current book; returns how many.
  // Winners and Losers only consider filled positions.
  int closeWhere(Scope scope, int symbol = -1) {
    auto &b = book();
    int n = 0;
    for (int i = int(b.orders.size()) - 1; i >= 0; i--) {
      auto &o = b.orders[i];
      long long p = profit(o);
      bool hit = scope == All || (scope == Symbol && o.symbol == symbol) ||
                 (!o.pending() && (scope == Winners ? p > 0 : scope == Losers && p < 0));
      if (hit) {
        close(b, i, o.size, o.pending() ? "Cancel" : "All");
        n++;
      }
    }
    return n;
  }
  // Closes a filled position and opens the same size the other way with the
  // same stop and target distances. Returns 0 on success, 1 if the position
  // could not be closed, 2 if it closed but the new order was rejected.
  int reverse(int i) {
    auto &b = book();
    if (i < 0 || i >= int(b.orders.size()) || b.orders[i].pending())
      return 1;
    Order next{};
    auto &o = b.orders[i];
    next.symbol = o.symbol;
    next.type = o.buy() ? 1 : 0;
    next.size = o.size;
    next.sl = o.sl;
    next.tp = o.tp;
    next.trail = o.trail;
    close(b, i, o.size, "Manual");
    return place(next) ? 0 : 2;
  }
  void stopOut() {
    for (auto &b : books)
      while (used(b) > 0 && 2 * equity(b) <= used(b)) {
        int k = -1;
        for (int i = 0; i < int(b.orders.size()); i++)
          if (!b.orders[i].pending() &&
              (k < 0 || profit(b.orders[i]) < profit(b.orders[k])))
            k = i;
        if (k < 0)
          break;
        close(b, k, b.orders[k].size, "StopOut");
      }
  }
  void advance() {
    for (auto &m : market)
      m.tick(t);
    t++;
    settle();
    stopOut();
  }
};
