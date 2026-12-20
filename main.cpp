// VitaTrader4: practice simulator and broker client (cTrader, OANDA) for the PS Vita.
// Drawn with the Astro UI kit (third_party/astro), the same kit VitaStream
// uses. Input arrives as SCE_CTRL bits so the logic below is the same on the
// Vita, on the desktop preview and in host tests.
#include "VitaMT4Engine/broker.hpp"
#include "VitaMT4Engine/net.hpp"
#include "VitaMT4Engine/session.hpp"
#include "analysis.hpp"
#include "credentials.hpp"
#include "storage.hpp"
#include "ea.hpp"
extern "C" {
#include "astro/astro.h"
}
#if defined(HOST_TEST) || defined(VT_DESKTOP)
#include "stubs.hpp"
#else
#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/ctrl.h>
#include <psp2/ime_dialog.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/notificationutil.h>
#include <psp2/sysmodule.h>
#include <psp2/system_param.h>
#endif
#include "VitaMT4Engine/https.hpp"
#include "VitaMT4Engine/ctbroker.hpp"
#include "VitaMT4Engine/ctrader.hpp"
#include <chrono>
#include <cstdarg>
#include <cstring>
#include <cstdio>
#include <ctime>
#include <memory>

// ------------------------------------------------------------------ state
Engine e;
int page = 0, sym = 0, frame = 1, zoom = 60, offset = 0, style = 0,
    indicator = 1, row = 0, field = 0;
bool paused = false, confirm = false, manage = false;
Order draft;
int qty = 1;
const char *notice = "";
const char *tabs[] = {"Markets", "Chart", "Trade", "Positions", "History", "Account", "EA"};
constexpr int tabCount = 7;
int alert = -1;
bool drawing = false;
int tool = 1, cx = 400, cy = 100, anchor = -1, anchorP = 0, price = 0, barNo = 0;
bool bulk = false, saveError = false, summary = false, quitting = false;
int selected = -1, scope = 0; // drawing being edited; bulk close scope
creds::Screen cred;
creds::Env credEnv{"ux0:data/VTRD00001/vault.bin", "ux0:data/VTRD00001/token.txt", {}, nullptr};
bool credOpen = false;
int textField = -1; // credential field waiting for keyboard text
const char *basePath = "ux0:data/VTRD00001/practice";
char netStatus[80] = "Network not started";
int netLink = 0; // 0 off, 1 connecting, 2 connected
int contrast = 0;
static_assert(studyCount - 1 == storage::maxIndicator, "update storage");

// OANDA. `broker` is null in host tests that don't need it.
vt::Broker *broker = nullptr;
vt::Broker::View bv;
std::uint64_t bvSeq = ~0ull, resultSeen = 0;
std::string brokerNote; // last command's outcome, kept for the ticket
std::string oandaId;    // trade or order being managed
bool oandaPending = false;
bool online() { return broker && bv.state == vt::Broker::State::Online; }
// The signed-in broker and account kind, e.g. "IC Markets cTrader demo".
const char *venueName() { return bv.venue.empty() ? "your broker" : bv.venue.c_str(); }
// Sim prices, or OANDA's while signed in. 0 when OANDA has none yet.
int bidOf(int s) { return online() ? int(bv.quotes[s].bid) : e.market[s].bid; }
int askOf(int s) { return online() ? int(bv.quotes[s].ask) : e.market[s].ask(); }

// ------------------------------------------------------------------ look
// Up and down colours: Astro's success and danger, or blue and orange in the
// high-contrast theme (distinct with red-green colour blindness).
AsColor upColor() { return contrast ? as_hex(0x4dacff) : as_theme()->success; }
AsColor downColor() { return contrast ? as_hex(0xff9d3a) : as_theme()->danger; }
void applyTheme() {
  as_theme_set(contrast ? AS_MODE_OLED : AS_MODE_DUSK, AS_ACCENT_SKY);
}
const char *fmt(const char *f, ...) {
  // Enough slots for every string one screen formats (a page of rows needs ~20).
  static char ring[64][192];
  static int k = 0;
  char *s = ring[k++ & 63];
  va_list a;
  va_start(a, f);
  vsnprintf(s, sizeof ring[0], f, a);
  va_end(a);
  return s;
}
void text(AsType t, float x, float y, AsColor c, AsAlign al, const char *s) {
  as_txt(t, s, x, y, c, al);
}
// "$12,345.67", sign first when negative.
const char *money(long long cents, const char *currency = "USD") {
  bool neg = cents < 0;
  unsigned long long u = neg ? 0ull - (unsigned long long)cents : cents;
  char digits[32];
  snprintf(digits, sizeof digits, "%llu", u / 100);
  std::string grouped;
  int n = int(strlen(digits));
  for (int i = 0; i < n; i++) {
    grouped += digits[i];
    if ((n - i - 1) % 3 == 0 && i < n - 1)
      grouped += ',';
  }
  const char *sym = !strcmp(currency, "USD") ? "$" : !strcmp(currency, "EUR") ? "\xe2\x82\xac"
                    : !strcmp(currency, "GBP") ? "\xc2\xa3" : "";
  if (!*sym)
    return fmt("%s%s.%02llu %s", neg ? "-" : "", grouped.c_str(), u % 100, currency);
  return fmt("%s%s%s.%02llu", neg ? "-" : "", sym, grouped.c_str(), u % 100);
}
const char *signedMoney(long long cents, const char *currency = "USD") {
  return cents > 0 ? fmt("+%s", money(cents, currency)) : money(cents, currency);
}
const char *pairName(int s) { return s >= 0 && s < symbolCount ? specs[s].label : "?"; }
// A price in the symbol's points as text with its own decimals.
const char *px(int s, long long p) {
  if (p <= 0 || s < 0 || s >= symbolCount)
    return "\xe2\x80\x94";
  int d = specs[s].digits;
  return fmt("%.*f", d, p / double(pow10(d)));
}
const char *currency() { return online() && !bv.account.currency.empty() ? bv.account.currency.c_str() : "USD"; }

// Header: tabs, source badge, clock and battery. Body titles sit below it.
void header() {
  AsRect top = as_frame_top();
  int t = as_tabs(as_id("tabs"), as_rect(top.x, top.y, 700, top.h), tabs, tabCount, page);
  extern void go(int p);
  extern bool btOpen, eaConfirm, watchOpen;
  if (t >= 0 && !quitting && !confirm && !bulk && !summary && !drawing && textField < 0 && !btOpen &&
      !eaConfirm && !watchOpen)
    go(t);
  extern bool eaActive();
  const char *badge = eaActive() ? "EA ON"
                      : !broker || bv.state == vt::Broker::State::Off ? "SIM"
                      : online() ? (bv.live ? "LIVE \xc2\xb7 VIEW" : "DEMO")
                      : bv.state == vt::Broker::State::Refused ? "REFUSED"
                                                               : "BROKER \xe2\x80\xa6";
  as_badge(as_right(top) - 100, as_cy(top), badge, online() || eaActive(), AS_AL_RIGHT);
  as_status(as_right(top), as_cy(top));
}
void title(const char *main, const char *meta) {
  AsRect b = as_frame_body();
  text(AS_T_TITLE, b.x, b.y - 4, as_theme()->text, AS_AL_LEFT, main);
  if (meta)
    as_txt(AS_T_META, meta, as_right(b), b.y + 4, as_theme()->text2, AS_AL_RIGHT);
}
struct Hint {
  int b, b2; // AsButton values; b2 = 0 for none
  const char *label;
};
void hints(std::initializer_list<Hint> list) {
  AsHint out[8];
  int n = 0;
  for (auto &h : list)
    if (n < 8)
      out[n++] = {AsButton(h.b), AsButton(h.b2), h.label};
  as_hints(as_frame_hints(), out, n);
}
// A dot coloured by state, then a label: the small status lines.
void dot(float x, float cy, AsColor c) { as_circle(x + 5, cy, 5, c); }

// ------------------------------------------------------------------ logic
bool checkpoint() {
  extern unsigned watchMask;
  saveError = !storage::save(basePath, e, {sym, frame, zoom, style, indicator, contrast, watchMask});
  return !saveError;
}
void go(int p) {
  drawing = false;
  credOpen = false;
  anchor = -1;
  bulk = summary = false;
  page = (p + tabCount) % tabCount;
  row = field = 0;
  manage = confirm = false;
  notice = "";
}

// OANDA rows for Positions: open trades, then pending orders.
struct Line {
  std::string id;
  int symbol, type; // engine order type: 0 buy, 1 sell, 2.. pending
  long long units, entry, sl, tp, pnl;
  bool pending;
};
std::vector<Line> oandaLines() {
  std::vector<Line> out;
  for (auto &t : bv.trades)
    if (t.symbol >= 0)
      out.push_back({t.id, t.symbol, t.units > 0 ? 0 : 1, t.units, t.price, t.sl, t.tp,
                     t.unrealized, false});
  for (auto &p : bv.pending)
    if (p.symbol >= 0) {
      int type = p.type == "LIMIT" ? 2 : 4;
      out.push_back({p.id, p.symbol, type + (p.units > 0 ? 0 : 1), p.units, p.price,
                     p.sl, p.tp, 0, true});
    }
  return out;
}
// Units of the base (currency, ounces, contracts) for hundredths of a lot.
long long unitsOf(int symbol, long long size) { return size * specs[symbol].lotUnits / 100; }
int unitsToLots(long long units, int symbol) { // in 0.01 lots, at least 1
  units = units * 100 / specs[symbol >= 0 && symbol < symbolCount ? symbol : 0].lotUnits;
  long long l = units < 0 ? -units : units;
  return int(l < 1 ? 1 : l > 100 ? 100 : l);
}
// Converts the ticket into a broker order. Prices are in the symbol's points.
vt::oanda::NewOrder oandaOrder(const Order &o) {
  vt::oanda::NewOrder n;
  n.symbol = o.symbol;
  n.units = unitsOf(o.symbol, o.size) * o.sign();
  n.size = o.size;
  n.type = !o.pending() ? n.Market : o.type >= 4 ? n.Stop : n.Limit;
  long long ask = askOf(o.symbol), bid = bidOf(o.symbol);
  long long entry = o.buy() ? ask : bid;
  if (o.pending())
    entry += (o.type >= 4 ? 1 : -1) * o.sign() * o.distance;
  n.price = o.pending() ? entry : 0;
  if (o.sl)
    n.sl = entry - o.sign() * o.sl;
  if (o.tp)
    n.tp = entry + o.sign() * o.tp;
  n.trail = o.trail;
  if (o.pending() && o.expiry)
    n.expiry = std::int64_t(time(nullptr)) + 60LL * o.expiry;
  return n;
}
bool send(const vt::Broker::Command &c) {
  std::string why;
  if (!broker->submit(c, why)) {
    static std::string kept;
    kept = why;
    notice = kept.c_str();
    return false;
  }
  notice = "Sent to the broker\xe2\x80\xa6";
  return true;
}

// ------------------------------------------------------------------ chart
std::vector<Bar> oandaBars;
const std::vector<Bar> &bars() {
  if (!online())
    return e.market[sym].candles[frame];
  oandaBars.clear();
  if (bv.candleSymbol == sym && bv.candleFrame == frame)
    for (auto &c : bv.candles)
      oandaBars.push_back({int(c.o), int(c.h), int(c.l), int(c.c)});
  return oandaBars;
}
void chart() {
  const AsTheme *T = as_theme();
  auto &v = bars();
  AsRect body = as_frame_body();
  AsRect card = as_rect(body.x, body.y + 48, body.w, body.h - 48);
  as_card(card);
  if (v.size() < 2) {
    as_empty(card, as_icon_clock, "Loading prices",
             "Candles from your broker arrive in a moment.", AS_NO_BTN, nullptr);
    title(pairName(sym), fmt("%s", periods[frame]));
    return;
  }
  const float X0 = card.x + 16, W = 800, Y0 = card.y + 16;
  int count = min(zoom, int(v.size()));
  offset = clamp(offset, 0, int(v.size()) - count);
  int end = int(v.size()) - offset, start = end - count;
  int lo = v[start].l - 1, hi = v[start].h + 1;
  for (int i = max(0, start - 20); i < end; i++) {
    lo = min(lo, v[i].l);
    hi = max(hi, v[i].h);
  }
  int pad = (hi - lo) / 12 + 1;
  lo -= pad;
  hi += pad;
  const Plot shown = plot(v, indicator);
  const bool pane = !shown.overlay;
  const int height = pane ? 200 : 300;
  const AsColor shades[] = {T->accent, T->text2, upColor(), downColor()};
  auto y = [&](double p) { return float(Y0 + height - height * (p - lo) / (hi - lo)); };
  title(pairName(sym), fmt("%s  \xc2\xb7  %s  \xc2\xb7  %s%s", periods[frame],
                       style == 0 ? "Candles" : style == 1 ? "Line" : "Bars",
                       studies[indicator], offset ? fmt("  \xc2\xb7  %d bars back", offset) : ""));
  text(AS_T_HEADING, body.x + 160, body.y, T->text, AS_AL_LEFT, px(sym, v[end - 1].c));
  for (int j = 0; j <= 4; j++) {
    int p = lo + (hi - lo) * j / 4;
    as_fill(as_rect(X0, y(p), W, 1), 0, T->hairline);
    text(AS_T_TINY, X0 + W + 8, y(p) - 10, T->text3, AS_AL_LEFT, px(sym, p));
  }
  float dx = W / count;
  for (int i = start; i < end; i++) {
    auto b = v[i];
    float x = X0 + dx * (i - start + .5f);
    AsColor c = b.c >= b.o ? upColor() : downColor();
    if (style == 1) {
      if (i > start)
        as_line(x - dx, y(v[i - 1].c), x, y(b.c), 2, T->accent);
    } else {
      as_fill(as_rect(x - .5f, y(b.h), 1, max(1.f, y(b.l) - y(b.h))), 0, c);
      float top = y(max(b.o, b.c)), h = max(1.f, fabsf(y(b.o) - y(b.c)));
      float w = max(1.f, dx * .64f);
      if (style == 0 && contrast && b.c < b.o) // hollow falling candles
        as_stroke(as_rect(x - w / 2, top, w, h), 0, 1, c);
      else if (style == 0)
        as_fill(as_rect(x - w / 2, top, w, h), 1, c);
      else {
        as_fill(as_rect(x - dx * .3f, y(b.o), dx * .3f, 2), 0, c);
        as_fill(as_rect(x, y(b.c), dx * .3f, 2), 0, c);
      }
    }
  }
  if (!pane)
    for (auto &t : shown.traces)
      for (int i = start; i < end; i++) {
        double now = t.v[i];
        if (!ind::has(now))
          continue;
        float x = X0 + dx * (i - start + .5f);
        if (t.kind == Plot::Dots) {
          if (now >= lo && now <= hi)
            as_circle(x, y(now), 1.5f, shades[t.color]);
        } else if (i > start && ind::has(t.v[i - 1]))
          as_line(x - dx, y(clamp(t.v[i - 1], double(lo), double(hi))), x,
                  y(clamp(now, double(lo), double(hi))), 1.5f, shades[t.color]);
      }
  auto level = [&](long long p, AsColor c) {
    if (p >= lo && p <= hi)
      as_fill(as_rect(X0, y(p), W, 1), 0, c);
  };
  if (online()) {
    for (auto &t : bv.trades)
      if (t.symbol == sym) {
        level(t.price, T->accent);
        level(t.sl, downColor());
        level(t.tp, upColor());
      }
  } else
    for (auto &o : e.book().orders)
      if (o.symbol == sym) {
        level(o.entry, T->accent);
        if (o.sl)
          level(o.stop(), downColor());
        if (o.tp)
          level(o.target(), upColor());
      }
  if (pane) {
    const float P0 = Y0 + height + 24, PH = card.y + card.h - 16 - P0;
    double low = shown.lo, high = shown.hi;
    if (std::isnan(low)) {
      low = INFINITY, high = -INFINITY;
      for (auto &t : shown.traces)
        for (int i = start; i < end; i++)
          if (ind::has(t.v[i]))
            low = min(low, t.v[i]), high = max(high, t.v[i]);
      for (double l : shown.levels)
        if (low <= high)
          low = min(low, l), high = max(high, l);
    }
    as_fill(as_rect(X0, P0 - 12, W, 1), 0, T->hairline);
    if (!(low <= high))
      text(AS_T_META, X0, P0 + 8, T->text2, AS_AL_LEFT, "More history required");
    else {
      if (high - low < 1e-9)
        low -= 1, high += 1;
      auto sy = [&](double val) { return float(P0 + PH - PH * (val - low) / (high - low)); };
      for (double l : shown.levels)
        as_fill(as_rect(X0, sy(l), W, 1), 0, T->hairline);
      char last[64] = "";
      int used = 0;
      for (auto &t : shown.traces) {
        double lastV = t.v[end - 1];
        for (int i = start; i < end; i++) {
          double now = t.v[i];
          if (!ind::has(now))
            continue;
          float x = X0 + dx * (i - start + .5f);
          if (t.kind == Plot::Histogram) {
            float zero = sy(clamp(0., low, high)), top = sy(now);
            as_fill(as_rect(x - dx * .3f, min(zero, top), dx * .6f, max(1.f, fabsf(zero - top))),
                    0, now >= 0 ? upColor() : downColor());
          } else if (i > start && ind::has(t.v[i - 1]))
            as_line(x - dx, sy(t.v[i - 1]), x, sy(now), 1.5f, shades[t.color]);
        }
        if (t.kind != Plot::Histogram && ind::has(lastV) && used < 40) {
          int n = snprintf(last + used, sizeof last - used, used ? " / %.2f" : "%.2f", lastV);
          used = n > 0 ? min(used + n, int(sizeof last) - 1) : used;
        }
      }
      text(AS_T_TINY, X0 + W + 8, P0, T->accent_text, AS_AL_LEFT, last);
    }
  }
  if (online()) { // drawings belong to the practice chart's bar numbers
    drawing = false;
    return;
  }
  const char *tools[] = {"", "Level", "Vertical", "Trend", "Rectangle", "Fib", "Alert"};
  int first = (e.t - 1) / frames[frame] - int(v.size()) + 1 + start;
  auto &list = e.marks[sym][frame];
  int placing = selected >= 0 ? list[selected].tool : tool;
  if (drawing) {
    cy = clamp(cy, 0, height);
    price = hi - int(double(cy) * (hi - lo) / height);
    barNo = first + min(count - 1, int(cx / dx));
    as_fill(as_rect(X0 + cx, Y0, 1, height), 0, T->text);
    as_fill(as_rect(X0, Y0 + cy, W, 1), 0, T->text);
    text(AS_T_TINY, X0 + W + 8, Y0 + cy - 10, T->text, AS_AL_LEFT, px(sym, price));
  }
  auto draw = [&](const Mark &mark, AsColor c) {
    float x1 = X0 + (mark.a - first + .5f) * dx, x2 = X0 + (mark.b - first + .5f) * dx;
    auto hor = [&](double p) {
      if (p >= lo && p <= hi)
        as_fill(as_rect(X0, y(p), W, 1), 0, c);
    };
    if (mark.tool == 1 || mark.tool == 6)
      hor(mark.p);
    if (mark.tool == 6 && mark.p >= lo && mark.p <= hi)
      as_badge(X0 + 4, y(mark.p) - 14, "ALERT", false, AS_AL_LEFT);
    if (mark.tool == 2 && x1 >= X0 && x1 <= X0 + W)
      as_fill(as_rect(x1, Y0, 1, height), 0, c);
    if (mark.tool == 5)
      for (double f : {0., .236, .382, .5, .618, .786, 1., 1.618})
        hor(mark.p + (mark.q - mark.p) * f);
    if (x1 >= X0 && x1 <= X0 + W && x2 >= X0 && x2 <= X0 + W) {
      float y1 = y(clamp(mark.p, lo, hi)), y2 = y(clamp(mark.q, lo, hi));
      if (mark.tool == 3)
        as_line(x1, y1, x2, y2, 1.5f, c);
      if (mark.tool == 4)
        as_stroke(as_rect(min(x1, x2), min(y1, y2), fabsf(x1 - x2), max(1.f, fabsf(y1 - y2))), 0, 1, c);
    }
  };
  for (int k = 0; k < maxMarks; k++)
    if (list[k].tool && !(drawing && k == selected && anchor >= 0))
      draw(list[k], drawing && k == selected ? T->text : T->warning);
  if (drawing && anchor >= 0)
    draw({placing, anchor, barNo, anchorP, price}, T->text);
  if (drawing) {
    static char help[96];
    if (selected >= 0)
      snprintf(help, sizeof help, "Editing %s %d", tools[placing], selected + 1);
    else
      snprintf(help, sizeof help, "%s tool", tools[tool]);
    text(AS_T_META, X0, card.y + card.h - 36, *notice ? T->warning : T->accent_text, AS_AL_LEFT,
         *notice ? notice : help);
  }
}

// ------------------------------------------------------------------ pages
int lastBid[symbolCount], tickDir[symbolCount];
unsigned watchMask = storage::Settings::allSymbols;
bool watchOpen = false;
int watchField = 0;
std::vector<int> watched() {
  std::vector<int> out;
  for (int i = 0; i < symbolCount; i++)
    if (watchMask & (1u << i))
      out.push_back(i);
  return out;
}
// Keeps the selected symbol on the watchlist.
void keepWatched() {
  if (!(watchMask & storage::Settings::allSymbols))
    watchMask = 1;
  if (!(watchMask & (1u << sym)))
    sym = watched().front();
}
void watchSheet() {
  as_scrim(0.6f);
  AsRect s = as_sheet(as_rect(100, 40, 760, 456), 1.f, true);
  text(AS_T_TITLE, s.x, s.y - 4, as_theme()->text, AS_AL_LEFT, "Instruments");
  as_txt(AS_T_META, "Choose what Markets shows", as_right(s), s.y + 10, as_theme()->text2, AS_AL_RIGHT);
  AsRowSpec rows[2][6]{};
  for (int c = 0; c < 2; c++)
    for (int r = 0; r < 6; r++) {
      int i = c * 6 + r;
      rows[c][r].label = pairName(i);
      rows[c][r].acc = AS_ACC_TOGGLE;
      rows[c][r].on = watchMask & (1u << i);
    }
  float half = (s.w - 24) / 2;
  AsHit a, b;
  as_group(as_id("watchL"), s.x, s.y + 40, half, rows[0], 6, watchField < 6 ? watchField : -1, &a);
  as_group(as_id("watchR"), s.x + half + 24, s.y + 40, half, rows[1], 6,
           watchField >= 6 ? watchField - 6 : -1, &b);
  extern void input(unsigned key);
  if (a.gesture == AS_G_TAP || b.gesture == AS_G_TAP) {
    watchField = a.gesture == AS_G_TAP ? a.index : 6 + b.index;
    input(SCE_CTRL_CROSS);
  }
  hints({{AS_UP, AS_DOWN, "Choose"}, {AS_LEFT, AS_RIGHT, "Column"}, {AS_CROSS, 0, "Show / hide"},
         {AS_CIRCLE, 0, "Done"}});
}
void watchInput(unsigned key) {
  int dx = !!(key & SCE_CTRL_RIGHT) - !!(key & SCE_CTRL_LEFT);
  int dy = !!(key & SCE_CTRL_DOWN) - !!(key & SCE_CTRL_UP);
  if (key & (SCE_CTRL_CIRCLE | SCE_CTRL_TRIANGLE)) {
    watchOpen = false;
    return;
  }
  watchField = (watchField + dy + symbolCount) % symbolCount;
  if (dx)
    watchField = (watchField + 6 * dx + symbolCount) % symbolCount;
  if (key & SCE_CTRL_CROSS) {
    unsigned bit = 1u << watchField;
    if ((watchMask & bit) && watched().size() == 1)
      notice = "Keep at least one instrument";
    else
      watchMask ^= bit;
    keepWatched();
  }
}
void markets() {
  const AsTheme *T = as_theme();
  AsRect body = as_frame_body();
  title("Markets", online() ? fmt("%s  \xc2\xb7  %s", venueName(), bv.account.id.c_str())
                            : fmt("Practice simulator  \xc2\xb7  Day %d  %02d:%02d%s", e.t / 1440 + 1,
                                  e.t / 60 % 24, e.t % 60, paused ? "  \xc2\xb7  Paused" : ""));
  float lw = 560, gy = body.y + 48;
  keepWatched();
  auto list = watched();
  int at = 0;
  for (int k = 0; k < int(list.size()); k++)
    if (list[k] == sym)
      at = k;
  const int per = 6;
  int first = at / per * per, shown = min(per, int(list.size()) - first);
  AsRowSpec rows[per]{};
  for (int k = 0; k < shown; k++) {
    rows[k].label = pairName(list[first + k]);
    rows[k].selected = list[first + k] == sym;
  }
  AsHit hit;
  as_group(as_id("markets"), body.x, gy, lw, rows, shown, watchOpen ? -1 : at - first, &hit);
  if (hit.gesture == AS_G_TAP && !quitting && !watchOpen) {
    sym = list[first + hit.index];
    offset = 0;
    go(1);
  }
  if (int(list.size()) > per)
    as_page_dots(body.x + lw / 2, gy + as_group_h(rows, shown) + 14, (int(list.size()) + per - 1) / per,
                 first / per);
  text(AS_T_TINY, body.x + 330, gy - 22, T->text3, AS_AL_RIGHT, "BID");
  text(AS_T_TINY, body.x + 450, gy - 22, T->text3, AS_AL_RIGHT, "ASK");
  text(AS_T_TINY, body.x + lw - 16, gy - 22, T->text3, AS_AL_RIGHT, "SPREAD PTS");
  for (int k = 0; k < shown; k++) {
    int i = list[first + k];
    int bid = bidOf(i), ask = askOf(i);
    if (bid != lastBid[i] && lastBid[i] && bid)
      tickDir[i] = bid > lastBid[i] ? 1 : -1;
    lastBid[i] = bid;
    float cy = gy + AS_HALF + AS_H_ROW * k + AS_H_ROW / 2 - (i == sym ? 2 : 0);
    float ty = as_text_center_y(cy, as_type(AS_T_BODY)->px, as_type(AS_T_BODY)->weight);
    bool closed = online() && !bv.quotes[i].tradeable;
    AsColor bc = closed ? T->text3 : tickDir[i] > 0 ? upColor() : tickDir[i] < 0 ? downColor() : T->text;
    text(AS_T_BODY, body.x + 330, ty, bc, AS_AL_RIGHT, px(i, bid));
    text(AS_T_BODY, body.x + 450, ty, closed ? T->text3 : T->text, AS_AL_RIGHT, px(i, ask));
    text(AS_T_BODY, body.x + lw - 16, ty, T->text2, AS_AL_RIGHT,
         bid && ask ? fmt("%d", ask - bid) : closed ? "closed" : "\xe2\x80\x94");
  }
  // Account card.
  AsRect card = as_rect(body.x + lw + 24, gy, body.w - lw - 24, AS_H_ROW * per + 2 * AS_HALF);
  as_card(card);
  AsRect in = as_inset(card, 20);
  long long balance, equity, used, free;
  if (online()) {
    balance = bv.account.balance, equity = bv.account.nav, used = bv.account.marginUsed,
    free = bv.account.marginAvailable;
  } else {
    auto &b = e.book();
    balance = b.balance, equity = e.equity(b), used = e.used(b), free = equity - used;
  }
  text(AS_T_META, in.x, in.y, T->text2, AS_AL_LEFT, "Equity");
  text(AS_T_DISPLAY, in.x, in.y + 22, T->text, AS_AL_LEFT, money(equity, currency()));
  struct {
    const char *k, *v;
    AsColor c;
  } lines[] = {{"Balance", money(balance, currency()), T->text},
               {"Profit / loss", signedMoney(equity - balance, currency()),
                equity >= balance ? upColor() : downColor()},
               {"Margin used", money(used, currency()), T->text},
               {"Free margin", money(free, currency()), T->text},
               {"Margin level", used ? fmt("%.1f%%", 100. * equity / used) : "\xe2\x80\x94",
                used && equity < used ? downColor() : T->text}};
  float ly = in.y + 92;
  for (auto &l : lines) {
    text(AS_T_CALLOUT, in.x, ly, T->text2, AS_AL_LEFT, l.k);
    text(AS_T_BODY, as_right(in), ly, l.c, AS_AL_RIGHT, l.v);
    ly += 32;
  }
  if (watchOpen)
    watchSheet();
  else if (online())
    hints({{AS_UP, AS_DOWN, "Select"}, {AS_CROSS, 0, "Chart"}, {AS_SQUARE, 0, "Trade"},
           {AS_TRIANGLE, 0, "Instruments"}});
  else
    hints({{AS_UP, AS_DOWN, "Select"}, {AS_CROSS, 0, "Chart"}, {AS_SQUARE, 0, "Trade"},
           {AS_TRIANGLE, 0, "Instruments"}, {AS_SELECT, 0, paused ? "Resume" : "Pause"}});
}

void ticket() {
  const AsTheme *T = as_theme();
  AsRect body = as_frame_body();
  bool oanda = online();
  int id = manage ? draft.id : e.nextId;
  title(manage ? (draft.pending() ? "Pending order" : "Position") : "New order",
        fmt("%s  \xc2\xb7  %s  \xc2\xb7  %s", pairName(draft.symbol), types[draft.type],
            manage && oanda ? fmt("#%s", oandaId.c_str())
            : oanda         ? (bv.live ? fmt("%s, read only", venueName()) : venueName())
                            : fmt("Practice #%d", id)));
  const char *fields[] = {"Order type", "Volume (lots)", "Entry gap (points)",
                          "Stop loss (points)", "Take profit (points)",
                          oanda ? "Send to broker" : "Place practice order"};
  const char *edits[] = {"Stop loss (points)", "Take profit (points)", "Save levels",
                         "Close volume (lots)", draft.pending() ? "Cancel order" : "Close position",
                         "Reverse position"};
  AsRowSpec rows[6]{};
  const char *values[6]{};
  for (int i = 0; i < 6; i++) {
    int k = manage ? (i < 2 ? i + 3 : i == 3 ? 6 : 7) : i;
    rows[i].label = manage ? edits[i] : fields[i];
    if (k == 0)
      values[i] = types[draft.type];
    if (k == 1 || k == 6)
      values[i] = fmt("%.2f", (k == 6 ? qty : draft.size) / 100.);
    if (k == 2)
      values[i] = draft.pending() ? fmt("%d", draft.distance) : "Market";
    if (k == 3 || k == 4) {
      int d = k == 3 ? draft.sl : draft.tp;
      values[i] = d ? fmt("%d", d) : "Off";
    }
    rows[i].value = values[i];
    rows[i].acc = values[i] ? AS_ACC_CYCLE : AS_ACC_CHEVRON;
    if ((!manage && i == 5) || (manage && (i == 2 || i == 4 || i == 5)))
      rows[i].acc = AS_ACC_CHEVRON;
    if (manage && i == 4)
      rows[i].danger = true;
    if (manage && i == 5)
      rows[i].disabled = draft.pending() || oanda;
    if (manage && i == 3)
      rows[i].disabled = draft.pending();
    if (!manage && i == 2)
      rows[i].disabled = !draft.pending();
  }
  float lw = 520, gy = body.y + 48;
  AsHit hit;
  as_group(as_id(manage ? "manage" : "ticket"), body.x, gy, lw, rows, 6, confirm ? -1 : field, &hit);
  extern void input(unsigned key);
  if (hit.gesture == AS_G_TAP && !confirm) {
    field = hit.index;
    if ((!manage && field == 5) || (manage && (field == 2 || field == 4 || field == 5)))
      input(SCE_CTRL_CROSS);
  }
  // Summary card.
  AsRect card = as_rect(body.x + lw + 24, gy, body.w - lw - 24, as_group_h(rows, 6));
  as_card(card);
  AsRect in = as_inset(card, 20);
  long long entry;
  if (manage)
    entry = draft.entry;
  else if (oanda) {
    auto n = oandaOrder(draft);
    entry = n.price ? n.price : draft.buy() ? askOf(draft.symbol) : bidOf(draft.symbol);
  } else
    entry = e.requested(draft);
  text(AS_T_META, in.x, in.y, T->text2, AS_AL_LEFT, manage ? "Entry" : "Expected entry");
  text(AS_T_DISPLAY, in.x, in.y + 22, T->text, AS_AL_LEFT, px(draft.symbol, entry));
  long long risk = e.toUsd(draft.symbol, 1LL * draft.sl * draft.size);
  struct {
    const char *k, *v;
    AsColor c;
  } lines[] = {
      {"Stop loss", draft.sl ? px(draft.symbol, entry - draft.sign() * draft.sl) : "Off", downColor()},
      {"Take profit", draft.tp ? px(draft.symbol, entry + draft.sign() * draft.tp) : "Off", upColor()},
      {"Risk", draft.sl ? money(risk) : "\xe2\x80\x94", T->text},
      {"Reward : risk", draft.sl ? fmt("%.2f", double(draft.tp) / draft.sl) : "\xe2\x80\x94", T->text},
      {"Trailing stop", draft.trail ? fmt("%d pts", draft.trail) : "Off", T->text},
      {"Expiry", draft.pending() && draft.expiry ? fmt("%d min", draft.expiry) : "None", T->text}};
  float ly = in.y + 84;
  for (auto &l : lines) {
    text(AS_T_CALLOUT, in.x, ly, T->text2, AS_AL_LEFT, l.k);
    text(AS_T_BODY, as_right(in), ly, l.c, AS_AL_RIGHT, l.v);
    ly += 30;
  }
  if (oanda && !brokerNote.empty())
    as_txt_fit(AS_T_META, brokerNote.c_str(), in.x, as_bottom(in) - 20, in.w,
               bv.resultOk ? upColor() : T->warning, AS_AL_LEFT);
  if (confirm) {
    const char *what = manage
        ? (field == 2 ? "Save the new stop loss and take profit?"
           : field == 4 ? fmt("%s %.2f lots of %s?", draft.pending() ? "Cancel" : "Close",
                              (draft.pending() ? draft.size : qty) / 100., pairName(draft.symbol))
                        : "Close this position and open the same size the other way?")
        : fmt("%s %.2f lots of %s%s.", types[draft.type], draft.size / 100., pairName(draft.symbol),
              oanda ? fmt(" on %s", venueName()) : " in the practice simulator");
    AsDialog d{manage ? "Confirm" : oanda ? "Send this order?" : "Place practice order?",
               what, "Back", oanda ? "Send" : "Confirm", manage && field == 4, 1};
    int choice = as_dialog(as_id("confirm"), &d, 1.f);
    if (choice == 1)
      input(SCE_CTRL_CROSS);
    else if (choice == 0)
      input(SCE_CTRL_CIRCLE);
    hints({{AS_CROSS, 0, oanda ? "Send" : "Confirm"}, {AS_CIRCLE, 0, "Back"}});
  } else if (manage)
    hints({{AS_UP, AS_DOWN, "Field"}, {AS_LEFT, AS_RIGHT, "Change"}, {AS_CROSS, 0, "Action"},
           {AS_CIRCLE, 0, "Back"}});
  else
    hints({{AS_UP, AS_DOWN, "Field"}, {AS_LEFT, AS_RIGHT, "Change"}, {AS_SQUARE, 0, "Trail"},
           {AS_TRIANGLE, 0, "Expiry"}, {AS_CROSS, 0, "Action"}, {AS_CIRCLE, 0, "Back"}});
}

void positions(bool hist) {
  const AsTheme *T = as_theme();
  AsRect body = as_frame_body();
  bool oanda = online();
  auto &b = e.book();
  std::vector<Line> lines;
  if (oanda && !hist)
    lines = oandaLines();
  int n = oanda ? (hist ? int(bv.closed.size()) : int(lines.size()))
                : (hist ? int(b.history.size()) : int(b.orders.size()));
  if (hist) {
    // Overall profit and loss: every close since the practice account was
    // reset, or the broker's recent closed trades.
    long long overall = 0;
    int wins = 0, count = 0;
    if (oanda) {
      for (auto &t : bv.closed)
        overall += t.realized, wins += t.realized > 0, count++;
    } else {
      overall = b.realized;
      for (auto &h : b.history)
        if (!h.order.pending())
          wins += h.cents > 0, count++;
    }
    title("History", fmt("%s  \xc2\xb7  %d trades  \xc2\xb7  %.0f%% won", oanda ? venueName() : "since reset",
                         count, count ? 100.0 * wins / count : 0.0));
    text(AS_T_HEADING, body.x + 130, body.y, overall > 0 ? upColor() : overall < 0 ? downColor() : T->text2,
         AS_AL_LEFT, fmt("Overall %s", signedMoney(overall, oanda ? currency() : "USD")));
  } else
    title("Positions", n ? fmt("%d of %d  \xc2\xb7  %s", row + 1, n, oanda ? venueName() : "Practice simulator")
                         : oanda ? venueName() : "Practice simulator");
  if (!n) {
    as_empty(as_rect(body.x, body.y + 48, body.w, body.h - 48),
             hist ? as_icon_clock : as_icon_list, hist ? "No closed trades yet" : "No open positions",
             oanda ? "Orders you send from the Trade tab appear here."
                   : "Open Trade to practise placing an order.",
             AS_NO_BTN, nullptr);
    hints({{AS_L, AS_R, "Tabs"}});
    return;
  }
  const int per = 4;
  int first = row / per * per;
  AsRowSpec rows[per]{};
  const char *pnl[per]{};
  long long pnlCents[per]{};
  int shown = 0;
  for (int i = first; i < min(n, first + per); i++, shown++) {
    int k = i - first;
    if (oanda && hist) {
      auto &t = bv.closed[i];
      rows[k].label = fmt("%s %.2f %s", t.units >= 0 ? "Buy" : "Sell", unitsToLots(t.units, t.symbol) / 100.,
                          t.symbol >= 0 ? pairName(t.symbol) : t.instrument.c_str());
      rows[k].detail = fmt("#%s  \xc2\xb7  %s \xe2\x86\x92 %s", t.id.c_str(), px(t.symbol, t.price), px(t.symbol, t.closePrice));
      pnlCents[k] = t.realized;
    } else if (oanda) {
      auto &l = lines[i];
      rows[k].label = fmt("%s %.2f %s", types[l.type], unitsToLots(l.units, l.symbol) / 100., pairName(l.symbol));
      rows[k].detail = fmt("#%s  \xc2\xb7  %s %s  \xc2\xb7  SL %s  \xc2\xb7  TP %s", l.id.c_str(),
                           l.pending ? "at" : "entry", px(l.symbol, l.entry), px(l.symbol, l.sl), px(l.symbol, l.tp));
      pnlCents[k] = l.pnl;
    } else {
      auto *f = hist ? &b.history[n - 1 - i] : nullptr;
      auto &o = hist ? f->order : b.orders[i];
      rows[k].label = fmt("%s %.2f %s", types[o.type], o.size / 100., pairName(o.symbol));
      rows[k].detail = fmt("#%d  \xc2\xb7  %s %s  \xc2\xb7  %s", o.id, hist ? "closed" : "entry",
                           px(o.symbol, o.entry), hist ? f->reason : o.pending() ? "Queued" : "Open");
      pnlCents[k] = hist ? f->cents : e.profit(o);
    }
    pnl[k] = signedMoney(pnlCents[k], currency());
    rows[k].acc = hist ? AS_ACC_NONE : AS_ACC_CHEVRON;
  }
  float gy = body.y + 48;
  AsHit hit;
  as_group(as_id(hist ? "history" : "positions"), body.x, gy, body.w, rows, shown,
           row - first, &hit);
  extern void input(unsigned key);
  if (hit.gesture == AS_G_TAP && !bulk) {
    row = first + hit.index;
    if (!hist)
      input(SCE_CTRL_CROSS);
  }
  for (int k = 0; k < shown; k++) {
    float cy = gy + AS_HALF + AS_H_ROW_DETAIL * k + AS_H_ROW_DETAIL / 2 - (k == row - first ? 2 : 0);
    float ty = as_text_center_y(cy, as_type(AS_T_LABEL)->px, as_type(AS_T_LABEL)->weight);
    text(AS_T_LABEL, body.x + body.w - (hist ? 24 : 64), ty,
         pnlCents[k] > 0 ? upColor() : pnlCents[k] < 0 ? downColor() : T->text2, AS_AL_RIGHT, pnl[k]);
  }
  if (n > per)
    as_page_dots(as_cx(body), gy + as_group_h(rows, shown) + 16, (n + per - 1) / per, row / per);
  if (hist)
    hints({{AS_UP, AS_DOWN, "Browse"}, {AS_TRIANGLE, 0, "Report"}});
  else
    hints({{AS_UP, AS_DOWN, "Browse"}, {AS_CROSS, 0, "Manage"}, {AS_TRIANGLE, 0, "Close several"}});
}

// Practice account choices: starting balance in dollars and leverage.
const int startBalances[] = {5, 10, 25, 50, 100, 250, 500, 1000, 5000, 10000, 50000, 100000};
const int leverages[] = {30, 100, 200, 500, 1000};
constexpr int balanceCount = 12, leverageCount = 5;
int balanceChoice = 9, leverageChoice = 1, acctField = 0;
bool resetConfirm = false;
void accountPage() {
  const AsTheme *T = as_theme();
  AsRect body = as_frame_body();
  title("Account", netStatus);
  float gy = body.y + 48, half = (body.w - 24) / 2;
  // Broker card.
  AsRect card = as_rect(body.x, gy, half, 320);
  as_card(card);
  AsRect in = as_inset(card, 20);
  text(AS_T_HEADING, in.x, in.y, T->text, AS_AL_LEFT, "Broker");
  auto st = broker ? bv.state : vt::Broker::State::Off;
  AsColor sc = st == vt::Broker::State::Online ? upColor()
               : st == vt::Broker::State::Refused ? downColor()
               : st == vt::Broker::State::Off ? T->text3 : T->warning;
  dot(in.x, in.y + 50, sc);
  text(AS_T_LABEL, in.x + 18, in.y + 38, T->text, AS_AL_LEFT, vt::stateName(st));
  as_txt_wrap(AS_T_CALLOUT,
              broker ? (bv.message.empty() ? "Sign in to a cTrader or OANDA account." : bv.message.c_str())
                     : "Network is off in this build.",
              in.x, in.y + 70, in.w, T->text2, AS_AL_LEFT, 2);
  if (online()) {
    text(AS_T_META, in.x, in.y + 130, T->text2, AS_AL_LEFT,
         fmt("%s%s  \xc2\xb7  %s", venueName(), bv.live ? " (read only)" : "", bv.account.id.c_str()));
    text(AS_T_DISPLAY, in.x, in.y + 156, T->text, AS_AL_LEFT, money(bv.account.nav, currency()));
    text(AS_T_META, in.x, in.y + 210, T->text2, AS_AL_LEFT,
         fmt("%d open  \xc2\xb7  %d pending", bv.account.openTrades, bv.account.pendingOrders));
  } else
    as_txt_wrap(AS_T_META,
                "cTrader (e.g. IC Markets): make an Open API app at openapi.ctrader.com and get a "
                "token from its Playground. Put client_id, client_secret and access_token in "
                "ux0:data/VTRD00001/token.txt, then import it.",
                in.x, in.y + 130, in.w, T->text3, AS_AL_LEFT, 5);
  // Practice simulator.
  float x2 = body.x + half + 24;
  text(AS_T_HEADING, x2, gy - 32, T->text, AS_AL_LEFT, "Practice simulator");
  AsRowSpec rows[6]{};
  for (int i = 0; i < 2; i++) {
    rows[i].label = fmt("Practice %d", i + 1);
    rows[i].value = money(e.equity(e.books[i]));
    rows[i].acc = AS_ACC_VALUE;
    rows[i].selected = i == e.account;
  }
  rows[2] = {nullptr, "Starting balance", nullptr, money(100LL * startBalances[balanceChoice]), AS_ACC_CYCLE};
  rows[3] = {nullptr, "Leverage", nullptr, fmt("1:%d", leverages[leverageChoice]), AS_ACC_CYCLE};
  rows[4] = {nullptr, fmt("Reset Practice %d", e.account + 1), nullptr, nullptr, AS_ACC_CHEVRON};
  rows[4].danger = true;
  rows[5].label = "High contrast";
  rows[5].acc = AS_ACC_TOGGLE;
  rows[5].on = contrast;
  AsHit hit;
  as_group(as_id("practice"), x2, gy, half, rows, 6, resetConfirm ? -1 : acctField, &hit);
  extern void input(unsigned key);
  if (hit.gesture == AS_G_TAP && !resetConfirm) {
    acctField = hit.index;
    input(SCE_CTRL_CROSS);
  }
  if (resetConfirm) {
    AsDialog d{fmt("Reset Practice %d?", e.account + 1),
               fmt("Its orders and history are cleared and it starts again with %s at 1:%d leverage.",
                   money(100LL * startBalances[balanceChoice]), leverages[leverageChoice]),
               "Back", "Reset", true, 0};
    int c = as_dialog(as_id("reset"), &d, 1.f);
    if (c == 1)
      input(SCE_CTRL_CROSS);
    else if (c == 0)
      input(SCE_CTRL_CIRCLE);
    hints({{AS_CROSS, 0, "Reset"}, {AS_CIRCLE, 0, "Back"}});
    return;
  }
  hints({{AS_UP, AS_DOWN, "Field"}, {AS_LEFT, AS_RIGHT, "Change"}, {AS_CROSS, 0, "Select"},
         {AS_TRIANGLE, 0, "Broker sign-in"}, {AS_SQUARE, 0, "Contrast"}});
}

void credentialPage() {
  const AsTheme *T = as_theme();
  AsRect body = as_frame_body();
  bool active = broker && bv.state != vt::Broker::State::Off;
  bool ct = cred.ctrader;
  title("Broker sign-in", cred.work != creds::Screen::Idle ? "Working\xe2\x80\xa6"
                          : cred.unlocked                 ? "Vault unlocked"
                          : cred.stored                   ? "Saved, locked"
                                                          : "Nothing saved");
  float gy = body.y + 48, half = (body.w - 24) / 2;
  auto hidden = [](bool set) { return set ? "Set (hidden)" : "Not set"; };
  AsRowSpec left[6]{}, right[6]{};
  left[0] = {nullptr, "Broker", nullptr, ct ? "cTrader" : "OANDA", AS_ACC_CYCLE};
  left[1] = {nullptr, "Environment", nullptr, cred.live ? "Live (read only)" : "Demo", AS_ACC_CYCLE};
  left[2] = {nullptr, "Account number", nullptr, cred.account.empty() ? "First on token" : cred.account.c_str(),
             AS_ACC_VALUE};
  left[3] = {nullptr, "Client ID", nullptr, ct ? hidden(!cred.clientId.empty()) : "Not used", AS_ACC_VALUE};
  left[4] = {nullptr, "Client secret", nullptr, ct ? hidden(!cred.clientSecret.empty()) : "Not used", AS_ACC_VALUE};
  left[3].disabled = left[4].disabled = !ct;
  left[5] = {nullptr, ct ? "Access token" : "API token", nullptr, hidden(!cred.token.empty()), AS_ACC_VALUE};
  right[0] = {nullptr, "Import sign-in file", nullptr, nullptr, AS_ACC_CHEVRON};
  right[1] = {nullptr, "Passphrase", nullptr, hidden(!cred.passphrase.empty()), AS_ACC_VALUE};
  right[2] = {nullptr, active ? "Sign out" : "Sign in", nullptr, nullptr, AS_ACC_CHEVRON};
  right[2].selected = !active;
  right[3] = {nullptr, "Save to vault", nullptr, nullptr, AS_ACC_CHEVRON};
  right[4] = {nullptr, "Unlock vault", nullptr, nullptr, AS_ACC_CHEVRON};
  right[5] = {nullptr, cred.confirmForget ? "Press \xe2\x9c\x95 again to erase" : "Forget saved sign-in",
              nullptr, nullptr, AS_ACC_CHEVRON};
  right[5].danger = true;
  bool busy = cred.work != creds::Screen::Idle || textField >= 0;
  AsHit a, b;
  as_group(as_id("credL"), body.x, gy, half, left, 6, busy || cred.field > 5 ? -1 : cred.field, &a);
  as_group(as_id("credR"), body.x + half + 24, gy, half, right, 6, busy || cred.field < 6 ? -1 : cred.field - 6, &b);
  extern void input(unsigned key);
  if (!busy && (a.gesture == AS_G_TAP || b.gesture == AS_G_TAP)) {
    cred.field = a.gesture == AS_G_TAP ? a.index : 6 + b.index;
    input(SCE_CTRL_CROSS);
  }
  // Messages come up as toasts; a refused sign-in also shows here.
  static std::string shown;
  if (!cred.message.empty() && cred.message != shown)
    as_toast_show(AS_TOAST_INFO, cred.message.c_str());
  shown = cred.message;
  (void)T;
  if (cred.confirmForget)
    hints({{AS_CROSS, 0, "Erase"}, {AS_CIRCLE, 0, "Cancel"}});
  else if (textField >= 0)
    hints({});
  else
    hints({{AS_UP, AS_DOWN, "Field"}, {AS_LEFT, AS_RIGHT, "Column / change"}, {AS_CROSS, 0, "Edit / run"},
           {AS_CIRCLE, 0, "Back"}});
}

void bulkSheet() {
  const char *scopes[] = {"Close everything", "Close profitable positions",
                          "Close losing positions", "Close this symbol"};
  const char *details[] = {"Every position and pending order", "Filled positions in profit",
                           "Filled positions at a loss", "Everything on the selected order's symbol"};
  as_scrim(0.6f);
  AsRect s = as_sheet(as_rect(220, 112, 520, 360), 1.f, true);
  text(AS_T_TITLE, s.x, s.y, as_theme()->text, AS_AL_LEFT, "Close several");
  AsRowSpec rows[4]{};
  for (int i = 0; i < 4; i++) {
    rows[i].label = scopes[i];
    rows[i].detail = details[i];
    rows[i].danger = i == scope;
  }
  AsHit hit;
  as_group(as_id("bulk"), s.x, s.y + 48, s.w, rows, 4, scope, &hit);
  extern void input(unsigned key);
  if (hit.gesture == AS_G_TAP) {
    scope = hit.index;
    input(SCE_CTRL_CROSS);
  }
  hints({{AS_UP, AS_DOWN, "Choose"}, {AS_CROSS, 0, "Close"}, {AS_CIRCLE, 0, "Back"}});
}

void report() {
  const AsTheme *T = as_theme();
  AsRect body = as_frame_body();
  auto &b = e.book();
  Summary r(b, e.t);
  title("Report", fmt("Practice %d  \xc2\xb7  last 100 records", e.account + 1));
  AsRect card = as_rect(body.x, body.y + 48, body.w, body.h - 48);
  as_card(card);
  AsRect in = as_inset(card, 24);
  struct {
    const char *k, *v;
  } stats[] = {{"Closed fills", fmt("%d", r.trades)},
               {"Win rate", fmt("%.1f%%", 100. * r.wins / max(1, r.trades))},
               {"Net", signedMoney(r.net)},
               {"24 hours", signedMoney(r.day)},
               {"7 days", signedMoney(r.week)},
               {"30 days", signedMoney(r.month)}};
  for (int i = 0; i < 6; i++) {
    float x = in.x + i * in.w / 6;
    text(AS_T_META, x, in.y, T->text2, AS_AL_LEFT, stats[i].k);
    text(AS_T_HEADING, x, in.y + 22, T->text, AS_AL_LEFT, stats[i].v);
  }
  long long v = 0, low = 0, high = 0;
  for (auto &h : b.history) {
    v += h.cents;
    low = min(low, v);
    high = max(high, v);
  }
  float top = in.y + 80, h = as_bottom(in) - top;
  auto y = [&](long long n) { return top + h - h * (n - low) / max(1LL, high - low); };
  as_fill(as_rect(in.x, y(0), in.w, 1), 0, T->hairline);
  v = 0;
  float step = in.w / max(1, int(b.history.size()));
  int k = 0;
  for (auto &f : b.history) {
    as_line(in.x + k * step, y(v), in.x + (k + 1) * step, y(v + f.cents), 2,
            f.cents >= 0 ? upColor() : downColor());
    v += f.cents;
    k++;
  }
  hints({{AS_SQUARE, 0, "Export CSV"}, {AS_CIRCLE, 0, "Back"}});
}

void quitDialog() {
  AsDialog d{saveError ? "Save failed" : "Save and exit?",
             saveError ? "The practice accounts could not be saved. Retry, or press \xe2\x96\xa1 to exit without saving."
                       : "Your practice accounts and chart settings are saved first.",
             "Resume", saveError ? "Retry" : "Save and exit", false, 1};
  int c = as_dialog(as_id("quit"), &d, 1.f);
  if (c == 1)
    as_input_inject(AS_CROSS);
  else if (c == 0)
    as_input_inject(AS_CIRCLE);
}


// ------------------------------------------------------------------ EA
// USD cents lost or won on 0.01 lot over `points`, at the prices shown now
// (broker prices while signed in).
long long usdPerLot(int symbol, long long points) {
  return quoteToUsd(symbol, Engine::quoteCents(symbol, points, 1), [](int s) { return bidOf(s); });
}
// The simulator as a place the EA trades. Its clock is simulated minutes.
struct SimVenue : ea::Venue {
  std::vector<Bar> bars;
  std::vector<std::pair<int, long long>> mine; // order id, ms opened
  bool ready() override { return true; }
  void quote(int s, int &bid, int &ask) override { bid = e.market[s].bid, ask = e.market[s].ask(); }
  const vector<Bar> &closedBars(int s) override {
    auto &v = e.market[s].candles[0];
    bars.assign(v.begin(), v.end() - (v.empty() ? 0 : 1)); // the last bar is still forming
    return bars;
  }
  long long barClock(int) override { return e.t; }
  long long nowMs() override { return e.t * 60000LL; }
  long long equity() override { return e.equity(e.book()); }
  long long lossPerLot(int s, long long points) override {
    return e.toUsd(s, Engine::quoteCents(s, points, 1));
  }
  std::vector<ea::Position> positions(int s) override {
    std::vector<ea::Position> out;
    std::vector<std::pair<int, long long>> still;
    for (auto &m : mine)
      for (auto &o : e.book().orders)
        if (o.id == m.first) {
          still.push_back(m);
          if (o.symbol == s)
            out.push_back({std::to_string(o.id), o.sign(), m.second, o.entry, o.sl ? o.stop() : 0,
                           o.tp ? o.target() : 0});
        }
    mine = still; // closed by stop or target meanwhile
    return out;
  }
  bool open(int s, int dir, int size, int stop, int target, std::string &why) override {
    Order o;
    o.symbol = s, o.type = dir > 0 ? 0 : 1, o.size = size;
    int entry = dir > 0 ? e.market[s].ask() : e.market[s].bid;
    o.sl = (entry - stop) * dir, o.tp = (target - entry) * dir;
    if (o.sl > 5000 || o.tp > 5000) {
      why = "stop or target beyond the simulator's 5,000-point limit";
      return false;
    }
    int id = e.nextId;
    if (!e.place(o)) {
      why = "margin, volume or levels";
      return false;
    }
    mine.push_back({id, nowMs()});
    return true;
  }
  bool moveStop(const ea::Position &p, int stop, std::string &why) override {
    auto &b = e.book();
    for (int i = 0; i < int(b.orders.size()); i++)
      if (std::to_string(b.orders[i].id) == p.id) {
        auto &o = b.orders[i];
        int sl = (o.entry - stop) * o.sign();
        if (sl == 0)
          sl = -1; // 0 means "no stop" here: break-even sits one point in profit
        if (e.edit(i, sl, o.tp))
          return true;
        why = "level too close to price";
        return false;
      }
    why = "gone";
    return false;
  }
  bool close(const ea::Position &p, std::string &why) override {
    auto &b = e.book();
    for (int i = 0; i < int(b.orders.size()); i++)
      if (std::to_string(b.orders[i].id) == p.id) {
        e.close(b, i, b.orders[i].size, "EA");
        return true;
      }
    why = "gone";
    return false;
  }
} simVenue;
// A broker demo account as a place the EA trades. Its bars merge the first
// long fetch with later short ones.
struct BrokerVenue : ea::Venue {
  std::vector<vt::oanda::Candle> merged;
  int mergedSymbol = -1;
  std::uint64_t seenSeq = ~0ull;
  std::vector<Bar> bars;
  void absorb() {
    if (bv.seq == seenSeq)
      return;
    seenSeq = bv.seq;
    if (bv.eaSymbol != mergedSymbol)
      merged.clear(), mergedSymbol = bv.eaSymbol;
    for (auto &c : bv.eaCandles) {
      while (!merged.empty() && merged.back().time >= c.time && !merged.back().complete)
        merged.pop_back();
      if (merged.empty() || c.time > merged.back().time)
        merged.push_back(c);
      else
        for (auto it = merged.rbegin(); it != merged.rend() && it->time >= c.time; ++it)
          if (it->time == c.time)
            *it = c;
    }
    if (merged.size() > 4000)
      merged.erase(merged.begin(), merged.end() - 4000);
  }
  bool ready() override { return online() && !bv.live && !bv.busy; }
  void quote(int s, int &bid, int &ask) override { bid = int(bv.quotes[s].bid), ask = int(bv.quotes[s].ask); }
  const vector<Bar> &closedBars(int s) override {
    absorb();
    bars.clear();
    if (mergedSymbol == s)
      for (auto &c : merged)
        if (c.complete)
          bars.push_back({int(c.o), int(c.h), int(c.l), int(c.c)});
    return bars;
  }
  long long barClock(int s) override {
    absorb();
    if (mergedSymbol != s)
      return -1;
    for (auto it = merged.rbegin(); it != merged.rend(); ++it)
      if (it->complete)
        return it->time;
    return -1;
  }
  long long nowMs() override {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
  }
  long long equity() override { return bv.account.nav; }
  long long lossPerLot(int s, long long points) override { return usdPerLot(s, points); }
  std::vector<ea::Position> positions(int s) override {
    std::vector<ea::Position> out;
    for (auto &t : bv.trades)
      if (t.symbol == s && t.clientId.rfind("ea-", 0) == 0)
        out.push_back({t.id, t.units > 0 ? 1 : -1, t.openTime * 1000, int(t.price), int(t.sl), int(t.tp)});
    return out;
  }
  bool open(int s, int dir, int size, int stop, int target, std::string &why) override {
    vt::Broker::Command c;
    c.kind = c.Order;
    c.order.symbol = s;
    c.order.units = unitsOf(s, size) * dir;
    if (!c.order.units)
      c.order.units = dir; // direction for cTrader; OANDA refuses below one unit
    c.order.size = size;
    c.order.sl = stop, c.order.tp = target;
    static unsigned n = 0;
    c.order.clientId = "ea-" + std::to_string((long long)time(nullptr)) + "-" + std::to_string(++n);
    return broker->submit(c, why);
  }
  bool moveStop(const ea::Position &p, int stop, std::string &why) override {
    vt::Broker::Command c;
    c.kind = c.Modify;
    c.id = p.id;
    c.sl = stop, c.tp = p.target; // the target stays
    c.order.symbol = bot().s.symbol;
    return broker->submit(c, why);
  }
  bool close(const ea::Position &p, std::string &why) override {
    vt::Broker::Command c;
    c.kind = c.Close;
    c.id = p.id;
    return broker->submit(c, why);
  }
  static ea::Runner &bot();
} brokerVenue;
ea::Runner bot;
ea::Runner &BrokerVenue::bot() { return ::bot; }
bool botOnBroker = false, eaConfirm = false, btOpen = false, btWaiting = false;
int eaField = 0, btSpread = 0, btBars = 0;
long long btStart = 0;
ea::Report bt;
ea::Settings btSettings;
const int btSlip = 2; // points charged on entries and on stop or time exits
bool eaActive() { return bot.running || bot.closing; }
ea::Venue &eaVenue() { return botOnBroker ? (ea::Venue &)brokerVenue : simVenue; }
void runBacktest(const vector<Bar> &bars, int spread) {
  btSettings = bot.s;
  ea::clampSettings(btSettings);
  int symbol = btSettings.symbol;
  btStart = online() ? bv.account.nav : e.equity(e.book());
  bt = ea::backtest(bars, btSettings, spread, btSlip, btStart,
                    [symbol](long long pts) { return usdPerLot(symbol, pts); });
  btSpread = spread, btBars = int(bars.size());
  btOpen = true;
}
void startBacktest() {
  ea::clampSettings(bot.s);
  if (online()) {
    broker->loadHistory(bot.s.symbol);
    btWaiting = true;
    notice = "Loading M1 history from the broker\xe2\x80\xa6";
  } else
    runBacktest(simVenue.closedBars(bot.s.symbol), e.market[bot.s.symbol].spread);
}
// Called every frame: finishes a broker backtest, keeps the EA ticking.
void eaFrame() {
  if (btWaiting && broker && !bv.historyLoading) {
    btWaiting = false;
    if (bv.historySymbol == bot.s.symbol && bv.history.size() > 100) {
      std::vector<Bar> bars;
      for (auto &c : bv.history)
        if (c.complete)
          bars.push_back({int(c.o), int(c.h), int(c.l), int(c.c)});
      auto &q = bv.quotes[bot.s.symbol];
      runBacktest(bars, q.bid && q.ask > q.bid ? int(q.ask - q.bid) : specs[bot.s.symbol].spread);
    } else
      notice = "Broker history unavailable; try again";
  }
  if (!eaActive())
    return;
  if (botOnBroker && !online()) { // signed out or connection lost
    bot.running = bot.closing = false;
    bot.status = "Stopped: broker disconnected";
    as_toast_show(AS_TOAST_ERROR, "EA stopped: broker disconnected");
    return;
  }
  bool wasRunning = bot.running;
  bot.tick(eaVenue());
  if (wasRunning && !bot.running)
    as_toast_show(AS_TOAST_ERROR, bot.status.c_str());
}
constexpr int eaFields = 11;
const char *eaFieldNames[eaFields] = {"Strategy",      "Symbol",          "Risk profile",   "Max spread (points)",
                                      "Max hold (seconds)", "Cooldown (seconds)", "Break-even at 1R",
                                      "ATR trailing stop", "Tick stop / target (points)", "Backtest", "Start EA"};
const int tickPairs[][2] = {{20, 40}, {30, 50}, {50, 80}, {80, 120}, {150, 250}, {300, 500}};
const char *eaValue(int f) {
  auto &st = bot.s;
  switch (f) {
  case 0: return ea::strategyNames[st.strategy];
  case 1: return pairName(st.symbol);
  case 2: return fmt("%s, %.1f%%", ea::profiles[st.profile].name, ea::profiles[st.profile].risk);
  case 3: return fmt("%d", st.maxSpread);
  case 4: return fmt("%d", st.maxHold);
  case 5: return fmt("%d", st.cooldown);
  case 8: return fmt("%d / %d", st.tickStop, st.tickTarget);
  }
  return nullptr;
}
void eaChange(int f, int dx) {
  auto &st = bot.s;
  auto step = [&](int v, const std::vector<int> &opts) {
    int k = 0;
    while (k < int(opts.size()) - 1 && opts[k] < v)
      k++;
    return opts[clamp(k + dx, 0, int(opts.size()) - 1)];
  };
  switch (f) {
  case 0: st.strategy += dx; break;
  case 1: st.symbol += dx; break;
  case 2: st.profile += dx; break;
  case 3: st.maxSpread = step(st.maxSpread, {5, 8, 10, 12, 15, 20, 30, 50, 80, 150, 300}); break;
  case 4: st.maxHold = step(st.maxHold, {10, 15, 30, 60, 120, 300, 600, 900}); break;
  case 5: st.cooldown = step(st.cooldown, {0, 15, 30, 60, 120, 300}); break;
  case 6: st.breakEven = !st.breakEven; break;
  case 7: st.trailing = !st.trailing; break;
  case 8: {
    int k = 0;
    while (k < 5 && tickPairs[k][0] < st.tickStop)
      k++;
    k = clamp(k + dx, 0, 5);
    st.tickStop = tickPairs[k][0], st.tickTarget = tickPairs[k][1];
    break;
  }
  }
  ea::clampSettings(st);
}
void btSheet() {
  const AsTheme *T = as_theme();
  as_scrim(0.6f);
  AsRect s = as_sheet(as_rect(56, 56, 848, 432), 1.f, true);
  text(AS_T_TITLE, s.x, s.y - 4, T->text, AS_AL_LEFT, "Backtest");
  as_txt_fit(AS_T_META,
             fmt("%s  \xc2\xb7  %s  \xc2\xb7  %s  \xc2\xb7  %d M1 bars (%.1f days)  \xc2\xb7  spread %d + slippage %d pts  "
                 "\xc2\xb7  from %s",
                 ea::strategyNames[btSettings.strategy], pairName(btSettings.symbol),
                 ea::profiles[btSettings.profile].name, btBars, btBars / 1440., btSpread, btSlip, money(btStart)),
             s.x, s.y + 34, s.w, T->text2, AS_AL_LEFT);
  if (bt.needsTicks) {
    as_txt_wrap(AS_T_BODY,
                "Adaptive momentum trades on live ticks, and no tick history is available in the app, so it "
                "can't be backtested here. Forward-test it on a demo account and judge it by its results there.",
                s.x, s.y + 80, s.w, T->warning, AS_AL_LEFT, 4);
    hints({{AS_CIRCLE, 0, "Close"}});
    return;
  }
  struct {
    const char *k, *v;
    AsColor c;
  } stats[] = {
      {"Net", signedMoney(bt.net), bt.net > 0 ? upColor() : bt.net < 0 ? downColor() : T->text},
      {"Return", fmt("%+.1f%%", 100.0 * bt.net / max(1LL, bt.start)), T->text},
      {"Trades", fmt("%d", bt.trades), T->text},
      {"Win rate", fmt("%.0f%%", bt.winRate()), T->text},
      {"Profit factor", bt.grossLoss ? fmt("%.2f", bt.profitFactor()) : "\xe2\x80\x94", T->text},
      {"Expectancy", bt.trades ? signedMoney(bt.expectancy()) : "\xe2\x80\x94", T->text},
      {"Drawdown", fmt("%s (%.1f%%)", money(bt.maxDrawdown), bt.maxDrawdownPct), T->text},
      {"Costs", money(bt.costs), T->text},
      {"Loss streak", fmt("%d", bt.lossStreak), T->text},
      {"Avg hold", fmt("%.1f min", bt.avgHoldBars), T->text}};
  for (int i = 0; i < 10; i++) {
    float x = s.x + (i % 5) * s.w / 5, y = s.y + 64 + (i / 5) * 48;
    text(AS_T_META, x, y, T->text2, AS_AL_LEFT, stats[i].k);
    text(AS_T_LABEL, x, y + 20, stats[i].c, AS_AL_LEFT, stats[i].v);
  }
  AsRect g = as_rect(s.x, s.y + 168, s.w, s.h - 168 - 64);
  long long lo = 0, hi = 0;
  for (auto c : bt.curve)
    lo = min(lo, c), hi = max(hi, c);
  auto y = [&](long long c) { return g.y + g.h - g.h * float(c - lo) / float(max(1LL, hi - lo)); };
  as_fill(as_rect(g.x, y(0), g.w, 1), 0, T->hairline);
  float step = g.w / max<size_t>(1, bt.curve.size());
  long long prev = 0;
  for (size_t i = 0; i < bt.curve.size(); i++) {
    as_line(g.x + i * step, y(prev), g.x + (i + 1) * step, y(bt.curve[i]), 2,
            bt.curve[i] >= prev ? upColor() : downColor());
    prev = bt.curve[i];
  }
  // The most common reason a signal was not taken.
  std::string why;
  int most = 0, skipped = 0;
  for (auto &kv : bt.rejected) {
    skipped += kv.second;
    if (kv.second > most)
      most = kv.second, why = kv.first;
  }
  const char *verdict =
      bt.trades == 0 && bt.minimumCapital > bt.start
          ? fmt("No trades: 0.01 lot risks more than the profile allows. Needs about %s.", money(bt.minimumCapital))
      : bt.trades < 30 ? "Too few trades to judge. Try more history, another symbol or another strategy."
      : bt.passes()    ? "Meets the research gates on this data (PF > 1.5, drawdown < 15%). Forward-test it on demo."
      : bt.net <= 0    ? "Loses money after costs on this data. Don't run it with these settings."
                       : "Profitable but misses the gates (PF > 1.5, drawdown < 15%). Not good enough to trust.";
  as_txt_fit(AS_T_CALLOUT, verdict, s.x, as_bottom(s) - 52, s.w,
             bt.passes() ? T->text : T->warning, AS_AL_LEFT);
  if (skipped)
    as_txt_fit(AS_T_META, fmt("%d signals skipped; most often: %s (%d)", skipped, why.c_str(), most), s.x,
               as_bottom(s) - 26, s.w, T->text3, AS_AL_LEFT);
  hints({{AS_CIRCLE, 0, "Close"}});
}
void eaPage() {
  const AsTheme *T = as_theme();
  AsRect body = as_frame_body();
  bool onBroker = eaActive() ? botOnBroker : online();
  long long today = eaActive() ? eaVenue().equity() - bot.dayStart : 0;
  title("EA", fmt("%s  \xc2\xb7  %s%s", onBroker ? venueName() : "Practice simulator", bot.status.c_str(),
                  eaActive() ? fmt("  \xc2\xb7  %d in / %d out  \xc2\xb7  today %s", bot.entries, bot.exits,
                                   signedMoney(today, onBroker ? currency() : "USD"))
                             : ""));
  AsAccessory acc = eaActive() ? AS_ACC_VALUE : AS_ACC_CYCLE;
  AsRowSpec left[6]{}, right[5]{};
  for (int i = 0; i < 6; i++)
    left[i] = {nullptr, eaFieldNames[i], nullptr, eaValue(i), acc};
  right[0] = {nullptr, eaFieldNames[6], nullptr, nullptr, AS_ACC_TOGGLE, bot.s.breakEven};
  right[1] = {nullptr, eaFieldNames[7], nullptr, nullptr, AS_ACC_TOGGLE, bot.s.trailing};
  right[2] = {nullptr, "Tick stop / target", nullptr, eaValue(8), acc};
  right[2].disabled = bot.s.strategy != ea::AdaptiveMomentum && bot.s.strategy != ea::HybridAdaptive;
  right[3] = {nullptr, btWaiting ? "Backtest (loading\xe2\x80\xa6)" : "Backtest", nullptr, nullptr, AS_ACC_CHEVRON};
  right[4] = {nullptr, eaActive() ? "Stop EA and close its trades" : "Start EA", nullptr, nullptr, AS_ACC_CHEVRON};
  right[4].danger = eaActive();
  right[4].selected = !eaActive();
  float gy = body.y + 48, half = (body.w - 24) / 2;
  bool modal = eaConfirm || btOpen || quitting;
  AsHit a, b;
  as_group(as_id("eaL"), body.x, gy, half, left, 6, modal || eaField > 5 ? -1 : eaField, &a);
  as_group(as_id("eaR"), body.x + half + 24, gy, half, right, 5, modal || eaField < 6 ? -1 : eaField - 6, &b);
  extern void input(unsigned key);
  if (!modal && (a.gesture == AS_G_TAP || b.gesture == AS_G_TAP)) {
    eaField = a.gesture == AS_G_TAP ? a.index : 6 + b.index;
    if (eaField >= 9 || eaField == 6 || eaField == 7)
      input(SCE_CTRL_CROSS);
  }
  float my = gy + as_group_h(right, 5) + 10;
  as_txt_wrap(AS_T_META, bot.last.empty() ? ea::strategyHelp[bot.s.strategy] : bot.last.c_str(),
              body.x + half + 24, my, half, T->text3, AS_AL_LEFT, 2);
  if (eaConfirm) {
    AsDialog d{"Start the EA?",
               online() ? fmt("It opens and closes trades on %s by itself until you stop it, risking %.1f%% of "
                              "equity a trade.",
                              venueName(), ea::profiles[bot.s.profile].risk)
                        : "It opens and closes trades in the practice simulator by itself until you stop it.",
               "Back", "Start", false, 1};
    int c = as_dialog(as_id("eastart"), &d, 1.f);
    if (c == 1)
      input(SCE_CTRL_CROSS);
    else if (c == 0)
      input(SCE_CTRL_CIRCLE);
    hints({{AS_CROSS, 0, "Start"}, {AS_CIRCLE, 0, "Back"}});
  } else if (btOpen)
    btSheet();
  else if (eaActive())
    hints({{AS_UP, AS_DOWN, "Field"}, {AS_SQUARE, 0, "Kill switch"}, {AS_CROSS, 0, "Select"}});
  else
    hints({{AS_UP, AS_DOWN, "Field"}, {AS_LEFT, AS_RIGHT, "Change"}, {AS_TRIANGLE, 0, "Backtest"},
           {AS_CROSS, 0, "Select"}});
}
// EA page keys. Settings are locked while it runs.
void eaInput(unsigned key) {
  int dx = !!(key & SCE_CTRL_RIGHT) - !!(key & SCE_CTRL_LEFT);
  int dy = !!(key & SCE_CTRL_DOWN) - !!(key & SCE_CTRL_UP);
  bool x = key & SCE_CTRL_CROSS;
  if (btOpen) {
    if (key & (SCE_CTRL_CIRCLE | SCE_CTRL_CROSS))
      btOpen = false;
    return;
  }
  if (eaConfirm) {
    if (key & SCE_CTRL_CIRCLE)
      eaConfirm = false;
    else if (x) {
      eaConfirm = false;
      botOnBroker = online();
      if (botOnBroker && bv.live) {
        notice = "Live trading is off in this build: use a demo account";
        return;
      }
      bot.start(eaVenue());
      notice = "EA started";
    }
    return;
  }
  if (key & SCE_CTRL_SQUARE) {
    if (eaActive()) {
      bot.stop("Stopped by kill switch");
      notice = "Kill switch: EA stopped, closing its trades";
    }
    return;
  }
  eaField = (eaField + dy + eaFields) % eaFields;
  bool toggle = x && (eaField == 6 || eaField == 7);
  if ((dx || toggle) && eaField < 9) {
    if (eaActive())
      notice = "Stop the EA to change its settings";
    else
      eaChange(eaField, dx ? dx : 1);
  }
  if ((x && eaField == 9) || (key & SCE_CTRL_TRIANGLE)) {
    if (!btWaiting)
      startBacktest();
  } else if (x && eaField == 10) {
    if (eaActive())
      bot.stop();
    else if (online() && bv.live)
      notice = "Live trading is off in this build: use a demo account";
    else
      eaConfirm = true;
  }
}

const char *shownNotice = "";
void screen() {
  as_backdrop();
  header();
  if (*notice && notice != shownNotice)
    as_toast_show(AS_TOAST_INFO, notice);
  shownNotice = notice;
  if (bulk)
    positions(false), bulkSheet();
  else if (summary)
    report();
  else if (page == 0)
    markets();
  else if (page == 1) {
    chart();
    if (drawing)
      hints({{AS_UP, AS_DOWN, "Move"}, {AS_CROSS, 0, anchor >= 0 ? "Finish" : selected >= 0 ? "Redraw" : "Place"},
             {AS_TRIANGLE, 0, selected >= 0 ? "Delete" : "Tool"}, {AS_SQUARE, 0, "Select"},
             {AS_CIRCLE, 0, "Done"}});
    else
      hints({{AS_LEFT, AS_RIGHT, "Pan"}, {AS_UP, AS_DOWN, "Zoom"}, {AS_CROSS, 0, "Period"},
             {AS_SQUARE, 0, "Style"}, {AS_TRIANGLE, 0, "Indicator"},
             {AS_SELECT, 0, online() ? "Draw (practice)" : "Draw"}});
  } else if (page == 2 || manage)
    ticket();
  else if (page == 3 || page == 4)
    positions(page == 4);
  else if (page == 6)
    eaPage();
  else if (credOpen)
    credentialPage();
  else
    accountPage();
  if (quitting)
    quitDialog();
}

// ------------------------------------------------------------------ input
void beginText(int field);
void textEntered(const std::string &text, bool accepted) {
  if (accepted && textField >= 0)
    creds::enter(cred, textField, text);
  textField = -1;
}
// The two broker sessions; main() sets them. Tests set `broker` directly.
vt::Broker *oandaSession = nullptr, *ctraderSession = nullptr;
void credentialInput(unsigned key) {
  if (cred.work != creds::Screen::Idle || textField >= 0)
    return;
  int dy = !!(key & SCE_CTRL_DOWN) - !!(key & SCE_CTRL_UP);
  int dx = !!(key & SCE_CTRL_RIGHT) - !!(key & SCE_CTRL_LEFT);
  if (key & SCE_CTRL_CIRCLE) {
    if (cred.confirmForget)
      cred.confirmForget = false;
    else
      credOpen = false;
    return;
  }
  if (dy) {
    cred.field = (cred.field + dy + creds::Count) % creds::Count;
    cred.confirmForget = false;
  }
  bool x = key & SCE_CTRL_CROSS;
  if ((dx || x) && cred.field == creds::Provider) {
    cred.ctrader = !cred.ctrader;
    return;
  }
  if ((dx || x) && cred.field == creds::Environment) {
    cred.live = !cred.live;
    return;
  }
  if (dx)
    cred.field = dx > 0 ? (cred.field < 6 ? cred.field + 6 : cred.field) : (cred.field >= 6 ? cred.field - 6 : cred.field);
  if (!x)
    return;
  bool active = broker && bv.state != vt::Broker::State::Off;
  switch (cred.field) {
  case creds::ClientId:
  case creds::ClientSecret:
    if (!cred.ctrader) {
      cred.message = "OANDA needs only the API token";
      break;
    }
    beginText(cred.field);
    break;
  case creds::Import:
    cred.work = creds::Screen::Importing;
    cred.message.clear();
    break;
  case creds::SignIn: {
    if (active) {
      broker->signOut();
      cred.message = "Signed out";
      break;
    }
    vt::Broker *want = cred.ctrader ? ctraderSession : oandaSession;
    if (want && want != broker) {
      if (broker)
        broker->signOut();
      broker = want;
      bvSeq = ~0ull; // read the new session's view
    }
    if (auto p = creds::signInProblem(cred))
      cred.message = p;
    else if (!broker)
      cred.message = "Networking is not available in this build";
    else {
      vt::Broker::Login login;
      login.live = cred.live;
      login.token = cred.token;
      login.account = cred.account;
      login.clientId = cred.clientId;
      login.clientSecret = cred.clientSecret;
      broker->signIn(login);
      cred.message = "Signing in\xe2\x80\xa6";
    }
    break;
  }
  case creds::Save:
    cred.work = creds::Screen::Saving;
    cred.message.clear();
    break;
  case creds::Unlock:
    if (cred.passphrase.empty())
      cred.message = "Enter the passphrase first";
    else {
      cred.work = creds::Screen::Unlocking;
      cred.message.clear();
    }
    break;
  case creds::Forget:
    if (cred.confirmForget)
      creds::forget(cred, credEnv.path);
    else
      cred.confirmForget = true;
    break;
  default:
    beginText(cred.field);
  }
}
// Fires price alerts whose level the latest M1 bar touched. Each alert fires
// once and is then removed. Returns the last symbol that fired, or -1.
int checkAlerts() {
  int fired = -1;
  for (int j = 0; j < symbolCount; j++) {
    auto b = e.market[j].candles[0].back();
    for (auto &list : e.marks[j])
      for (auto &m : list)
        if (m.tool == 6 && m.p >= b.l && m.p <= b.h) {
          alert = fired = j;
          m = {};
        }
  }
  return fired;
}
// Also raises a system notification so the alert is seen outside the app.
void notify(int symbol) {
  as_toast_show(AS_TOAST_INFO, fmt("Practice alert: %s at %s", pairName(symbol), px(symbol, e.market[symbol].bid)));
#if defined(HOST_TEST) || defined(VT_DESKTOP)
  (void)symbol;
#else
  char text[64];
  snprintf(text, sizeof text, "VitaTrader4 practice alert: %s at %s", pairName(symbol),
           px(symbol, e.market[symbol].bid));
  SceWChar16 wide[64];
  int i = 0;
  for (; text[i] && i < 63; i++)
    wide[i] = SceWChar16(text[i]);
  wide[i] = 0;
  sceNotificationUtilSendNotification(wide);
#endif
}
// OANDA versions of the ticket and manage actions.
void oandaConfirm() {
  using C = vt::Broker::Command;
  C c;
  if (!manage) {
    c.kind = C::Order;
    c.order = oandaOrder(draft);
  } else if (field == 2) {
    if (oandaPending) {
      notice = "Edit a pending order's levels in your broker's platform";
      return;
    }
    c.kind = C::Modify;
    c.id = oandaId;
    c.order.symbol = draft.symbol;
    c.sl = draft.sl ? draft.entry - draft.sign() * draft.sl : 0;
    c.tp = draft.tp ? draft.entry + draft.sign() * draft.tp : 0;
  } else if (field == 4) {
    c.kind = oandaPending ? C::Cancel : C::Close;
    c.id = oandaId;
    c.units = oandaPending || qty >= draft.size ? 0 : unitsOf(draft.symbol, qty);
    c.order.symbol = draft.symbol;
    c.order.size = oandaPending || qty >= draft.size ? 0 : qty;
  } else {
    notice = "Reverse is practice only";
    return;
  }
  if (send(c))
    go(manage ? 3 : 2);
}
void input(unsigned key) {
  if (key)
    alert = -1;
  auto &b = e.book();
  int dx = !!(key & SCE_CTRL_RIGHT) - !!(key & SCE_CTRL_LEFT);
  int dy = !!(key & SCE_CTRL_DOWN) - !!(key & SCE_CTRL_UP);
  bool x = key & SCE_CTRL_CROSS;
  bool oanda = online();
  if (bulk) {
    scope = clamp(scope + dy, 0, 3);
    if (x) {
      if (oanda) {
        // One close or cancel per matching line; each goes out on its own.
        auto lines = oandaLines();
        int sel = row < int(lines.size()) ? lines[row].symbol : -1;
        int sent = 0;
        for (auto &l : lines) {
          bool hit = scope == 0 || (scope == 3 && l.symbol == sel) ||
                     (!l.pending && (scope == 1 ? l.pnl > 0 : scope == 2 && l.pnl < 0));
          if (hit && sent == 0) {
            vt::Broker::Command c;
            c.kind = l.pending ? c.Cancel : c.Close;
            c.id = l.id;
            sent += send(c);
          }
        }
        if (!sent && !*notice)
          notice = "Nothing matched";
        else if (sent)
          notice = "Closing one at a time: repeat until none are left";
      } else {
        int symbol = row < int(b.orders.size()) ? b.orders[row].symbol : -1;
        e.closeWhere(Engine::Scope(scope), symbol);
      }
    }
    if (x || (key & SCE_CTRL_CIRCLE)) {
      const char *keep = notice;
      go(3);
      notice = keep;
    }
    return;
  }
  if (credOpen) {
    credentialInput(key);
    return;
  }
  if (watchOpen && page == 0) {
    watchInput(key);
    return;
  }
  if (resetConfirm) {
    if (x) {
      e.reset(e.account, 100LL * startBalances[balanceChoice], leverages[leverageChoice]);
      static char done[96];
      snprintf(done, sizeof done, "Practice %d reset: %s at 1:%d", e.account + 1,
               money(100LL * startBalances[balanceChoice]), leverages[leverageChoice]);
      notice = done;
      checkpoint();
    }
    if (x || (key & SCE_CTRL_CIRCLE))
      resetConfirm = false;
    return;
  }
  if (page == 6 && (btOpen || eaConfirm || !(key & (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER | SCE_CTRL_SELECT)))) {
    eaInput(key);
    return;
  }
  if (summary) {
    if (key & SCE_CTRL_CIRCLE)
      go(4);
#if !defined(HOST_TEST) && !defined(VT_DESKTOP)
    else if (key & SCE_CTRL_SQUARE)
      notice = storage::report(string(basePath) + (e.account ? "2.csv" : "1.csv"), b)
                   ? "CSV saved"
                   : "Export failed";
#endif
    return;
  }
  if (drawing) {
    if (key)
      notice = "";
    cx = clamp(cx + dx * 6, 0, 799);
    cy = clamp(cy + dy * 2, 0, 300);
    auto &list = e.marks[sym][frame];
    if (key & SCE_CTRL_SQUARE) { // select the next drawing, then none
      anchor = -1;
      int k = selected + 1;
      while (k < maxMarks && !list[k].tool)
        k++;
      selected = k < maxMarks ? k : -1;
    }
    if (key & SCE_CTRL_TRIANGLE) {
      anchor = -1;
      if (selected >= 0) {
        list[selected] = {};
        selected = -1;
      } else
        tool = tool % 6 + 1;
    }
    if (key & (SCE_CTRL_CIRCLE | SCE_CTRL_SELECT)) {
      drawing = false;
      anchor = -1;
      selected = -1;
    } else if (x) {
      int t = selected >= 0 ? list[selected].tool : tool;
      int slot = selected;
      for (int k = 0; slot < 0 && k < maxMarks; k++)
        if (!list[k].tool)
          slot = k;
      if (slot < 0)
        notice = "8 drawings per chart. Square selects one to delete.";
      else if (t >= 3 && t <= 5 && anchor < 0) {
        anchor = barNo;
        anchorP = price;
      } else {
        list[slot] = {t, anchor < 0 ? barNo : anchor, barNo, anchor < 0 ? price : anchorP, price};
        anchor = -1;
        selected = -1;
      }
    }
    return;
  }
  if (key & SCE_CTRL_CIRCLE) {
    if (confirm)
      confirm = false;
    else
      go(manage ? 3 : 0);
    return;
  }
  if (confirm) {
    if (!x)
      return;
    confirm = false;
    if (oanda) {
      oandaConfirm();
      return;
    }
    if (manage) {
      if (field == 2 && !e.edit(row, draft.sl, draft.tp)) {
        notice = "Invalid levels for current price";
        return;
      }
      if (field == 4)
        e.close(b, row, qty, draft.pending() ? "Cancel" : "Manual");
      if (field == 5 && e.reverse(row) == 2) {
        go(3);
        notice = "Closed, but the reverse order was rejected for margin";
        return;
      }
    } else if (!e.place(draft)) {
      notice = "Check margin, volume, levels or 32 order limit";
      return;
    }
    go(3);
    return;
  }
  if (key & SCE_CTRL_SELECT) {
    if (page == 0 && !oanda) {
      paused = !paused;
      return;
    }
    if (page == 1) {
      if (oanda)
        notice = "Drawings are for the practice chart. Sign out to use them.";
      else
        drawing = true;
      return;
    }
    offset = 0;
    go(1);
    return;
  }
  if (key & (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER)) {
    go(page + ((key & SCE_CTRL_LTRIGGER) ? -1 : 1));
    draft = Order{};
    draft.symbol = sym;
    return;
  }
  if (page == 0) {
    if (dy) {
      keepWatched();
      auto list = watched();
      int at = 0;
      for (int k = 0; k < int(list.size()); k++)
        if (list[k] == sym)
          at = k;
      sym = list[(at + dy + int(list.size())) % int(list.size())];
      offset = 0;
    }
    if (x)
      go(1);
    else if (key & SCE_CTRL_SQUARE) {
      draft = Order{};
      draft.symbol = sym;
      go(2);
    } else if (key & SCE_CTRL_TRIANGLE) {
      watchOpen = true;
      watchField = sym;
    }
  } else if (page == 1) {
    if (x) {
      frame = (frame + 1) % 9;
      offset = 0;
    }
    zoom = clamp(zoom + dy * 6, 24, 96);
    offset = clamp(offset - dx * 5, 0, 512);
    if (key & SCE_CTRL_SQUARE)
      style = (style + 1) % 3;
    if (key & SCE_CTRL_TRIANGLE)
      indicator = (indicator + 1) % studyCount;
  } else if (page == 2 || manage) {
    if (!manage) {
      if (key & SCE_CTRL_SQUARE)
        draft.trail = (draft.trail + 50) % 250;
      if (key & SCE_CTRL_TRIANGLE)
        draft.expiry = (draft.expiry + 60) % 300;
    }
    if (dx || dy)
      notice = "";
    int n = 6;
    field = (field + dy + n) % n;
    if (manage) {
      if (field == 3 && !draft.pending())
        qty = clamp(qty + dx, 1, draft.size);
      if (x && (field == 2 || field == 4 || (field == 5 && !draft.pending())))
        confirm = true;
    } else {
      if (field == 0)
        draft.type = (draft.type + 6 + dx) % 6;
      if (field == 1)
        draft.size = clamp(draft.size + dx, 1, 100);
      if (field == 2)
        draft.distance = clamp(draft.distance + 10 * dx, 20, 5000);
      if (field == 5 && x) {
        if (oanda && bv.live)
          notice = "Live trading is off in this build: use a demo account";
        else if (oanda && !askOf(draft.symbol))
          notice = "No broker price yet for this symbol";
        else
          confirm = true;
      }
    }
    int f = manage ? field : field - 3;
    if (f == 0 || f == 1) {
      int &value = f == 0 ? draft.sl : draft.tp;
      value = clamp(value + 20 * dx, 0, 5000);
    }
  } else if (page == 3 || page == 4) {
    if (key & SCE_CTRL_TRIANGLE) {
      if (page == 3 && (oanda ? !oandaLines().empty() : !b.orders.empty())) {
        bulk = true;
        scope = 0;
      }
      if (page == 4) {
        if (oanda)
          notice = "The report covers the practice simulator";
        else
          summary = true;
      }
      return;
    }
    int n = oanda ? (page == 3 ? int(oandaLines().size()) : int(bv.closed.size()))
                  : (page == 3 ? int(b.orders.size()) : int(b.history.size()));
    row = clamp(row + dy, 0, max(0, n - 1));
    if (x && page == 3 && n) {
      manage = true;
      field = 0;
      notice = "";
      if (oanda) {
        auto l = oandaLines()[row];
        draft = Order{};
        draft.symbol = l.symbol;
        draft.type = l.type;
        draft.size = unitsToLots(l.units, l.symbol);
        draft.entry = int(l.entry);
        draft.sl = l.sl ? int(std::llabs(l.entry - l.sl)) : 0;
        draft.tp = l.tp ? int(std::llabs(l.tp - l.entry)) : 0;
        oandaId = l.id;
        oandaPending = l.pending;
      } else
        draft = b.orders[row];
      qty = draft.size;
    }
  } else if (key & SCE_CTRL_SQUARE || (x && acctField == 5)) {
    contrast = 1 - contrast;
    applyTheme();
  } else if (dy || dx || x) {
    acctField = (acctField + dy + 6) % 6;
    int step = dx ? dx : x ? 1 : 0;
    if (acctField == 2 && step)
      balanceChoice = (balanceChoice + step + balanceCount) % balanceCount;
    else if (acctField == 3 && step)
      leverageChoice = (leverageChoice + step + leverageCount) % leverageCount;
    else if (x && acctField < 2)
      e.account = acctField;
    else if (x && acctField == 4)
      resetConfirm = true;
  } else if (key & SCE_CTRL_TRIANGLE) {
    credOpen = true;
    cred.field = 0;
    cred.message.clear();
    cred.stored = vt::vault::load(credEnv.path).has_value();
  }
}
// Copies the broker's latest state for this frame and reports finished commands.
void syncBroker() {
  if (!broker)
    return;
  broker->watch(sym, frame);
  broker->watchEa((bot.running && botOnBroker) || page == 6 ? bot.s.symbol : -1);
  auto s = broker->seq();
  if (s == bvSeq)
    return;
  bv = broker->view();
  bvSeq = s;
  if (bv.resultSeq != resultSeen) {
    resultSeen = bv.resultSeq;
    brokerNote = bv.result;
    as_toast_show(bv.resultOk ? AS_TOAST_SUCCESS : AS_TOAST_ERROR, brokerNote.c_str());
  }
  if (online() && cred.account.empty())
    cred.account = bv.account.id; // so the sign-in can be saved
  if (!online() && (manage || bulk) && !oandaId.empty()) {
    go(3); // the OANDA line being edited is gone
    oandaId.clear();
  }
  if (bv.state == vt::Broker::State::Refused && credOpen && cred.message.find("Signing") == 0)
    cred.message = bv.message;
}

#if defined(HOST_TEST) || defined(VT_DESKTOP)
void beginText(int field) { textField = field; }
#else
SceWChar16 imeTitle[64], imeInitial[520], imeBuffer[520];
void beginText(int field) {
  bool secret = field == creds::Token || field == creds::Passphrase || field == creds::ClientSecret;
  const char *title = creds::fieldNames[field];
  int i = 0;
  for (; title[i] && i < 63; i++)
    imeTitle[i] = SceWChar16(title[i]);
  imeTitle[i] = 0;
  const std::string &init = field == creds::Account    ? cred.account
                            : field == creds::ClientId ? cred.clientId
                                                       : std::string();
  for (i = 0; i < int(init.size()) && i < 519; i++)
    imeInitial[i] = SceWChar16((unsigned char)init[i]);
  imeInitial[i] = 0;
  memset(imeBuffer, 0, sizeof imeBuffer);
  SceImeDialogParam param;
  sceImeDialogParamInit(&param);
  param.supportedLanguages = SCE_IME_LANGUAGE_ENGLISH;
  param.type = field == creds::Account ? SCE_IME_TYPE_EXTENDED_NUMBER : SCE_IME_TYPE_BASIC_LATIN;
  param.option = SCE_IME_OPTION_NO_AUTO_CAPITALIZATION | (secret ? SCE_IME_OPTION_NO_ASSISTANCE : 0);
  param.dialogMode = SCE_IME_DIALOG_DIALOG_MODE_WITH_CANCEL;
  param.textBoxMode = secret ? SCE_IME_DIALOG_TEXTBOX_MODE_PASSWORD : SCE_IME_DIALOG_TEXTBOX_MODE_WITH_CLEAR;
  param.title = imeTitle;
  param.maxTextLength = field == creds::Account ? 32 : field == creds::Token ? 512 : field == creds::ClientSecret ? 256 : 128;
  param.initialText = imeInitial;
  param.inputTextBuffer = imeBuffer;
  if (sceImeDialogInit(&param) >= 0)
    textField = field;
  else
    cred.message = "Keyboard unavailable";
}
// Polls the keyboard; converts its UTF-16 text to UTF-8 and wipes buffers.
void pollText() {
  if (textField < 0 || sceImeDialogGetStatus() != SCE_COMMON_DIALOG_STATUS_FINISHED)
    return;
  SceImeDialogResult result{};
  sceImeDialogGetResult(&result);
  std::string text;
  for (int i = 0; i < 519 && imeBuffer[i]; i++) {
    unsigned c = imeBuffer[i];
    if (c >= 0xd800 && c < 0xdc00 && imeBuffer[i + 1] >= 0xdc00 && imeBuffer[i + 1] < 0xe000)
      c = 0x10000 + ((c - 0xd800) << 10) + (imeBuffer[++i] - 0xdc00);
    if (c < 0x80)
      text += char(c);
    else if (c < 0x800)
      text += char(0xc0 | c >> 6), text += char(0x80 | (c & 63));
    else if (c < 0x10000)
      text += char(0xe0 | c >> 12), text += char(0x80 | ((c >> 6) & 63)), text += char(0x80 | (c & 63));
    else
      text += char(0xf0 | c >> 18), text += char(0x80 | ((c >> 12) & 63)),
          text += char(0x80 | ((c >> 6) & 63)), text += char(0x80 | (c & 63));
  }
  sceImeDialogTerm();
  memset(imeBuffer, 0, sizeof imeBuffer);
  textEntered(text, result.button == SCE_IME_DIALOG_BUTTON_ENTER);
  std::fill(text.begin(), text.end(), '\0');
}
#endif

// Astro's input as SCE_CTRL bits: directions and shoulders repeat, the rest
// fire once per press. Tapped hints arrive here as presses too.
unsigned keysFromAstro() {
  const AsInput *in = as_in();
  unsigned k = 0;
  struct {
    AsButton b;
    unsigned bit;
    bool repeat;
  } map[] = {{AS_UP, SCE_CTRL_UP, true},          {AS_DOWN, SCE_CTRL_DOWN, true},
             {AS_LEFT, SCE_CTRL_LEFT, true},      {AS_RIGHT, SCE_CTRL_RIGHT, true},
             {AS_CROSS, SCE_CTRL_CROSS, false},   {AS_CIRCLE, SCE_CTRL_CIRCLE, false},
             {AS_SQUARE, SCE_CTRL_SQUARE, false}, {AS_TRIANGLE, SCE_CTRL_TRIANGLE, false},
             {AS_L, SCE_CTRL_LTRIGGER, false},    {AS_R, SCE_CTRL_RTRIGGER, false},
             {AS_SELECT, SCE_CTRL_SELECT, false}, {AS_START, SCE_CTRL_START, false}};
  for (auto &m : map)
    if ((m.repeat ? in->nav : in->pressed) & (1u << m.b))
      k |= m.bit;
  // Right stick zooms the chart, a step every 8 frames while held.
  static int stickFrames = 0;
  if (page == 1 && !drawing && fabsf(in->ry) > 0.5f) {
    if (stickFrames++ % 8 == 0)
      k |= in->ry < 0 ? SCE_CTRL_UP : SCE_CTRL_DOWN;
  } else
    stickFrames = 0;
  return k;
}
// One frame of logic for keys already read. Returns false to quit.
int timer = 0;
bool frameLogic(unsigned key) {
  if (textField >= 0) // the system keyboard has the controls
    key = 0;
  if (quitting) {
    if ((key & SCE_CTRL_CROSS) && checkpoint())
      return false;
    if (saveError && (key & SCE_CTRL_SQUARE))
      return false;
    if (key & SCE_CTRL_CIRCLE)
      quitting = false;
  } else if (key & SCE_CTRL_START)
    quitting = true;
  else if (key)
    input(key);
  eaFrame();
  // Chart touch: drag to pan.
  if (page == 1 && !drawing && !quitting) {
    AsRect body = as_frame_body();
    AsRect area = as_rect(body.x, body.y + 48, body.w, body.h - 48);
    AsId id = as_id("chartpan");
    as_touch_item(id, area, AS_TOUCH_DRAG);
    static float lastX = -1;
    float fx, fy;
    if (as_touch_drag(id, &fx, &fy)) {
      if (lastX >= 0 && fabsf(fx - lastX) > 6) {
        offset = clamp(offset + int((fx - lastX) / 6), 0, 512);
        lastX = fx;
      } else if (lastX < 0)
        lastX = fx;
    } else
      lastX = -1;
  } else if (!quitting && !drawing && !bulk && !confirm && textField < 0 && !credOpen) {
    int s = as_swipe();
    if (s)
      input(s > 0 ? SCE_CTRL_RTRIGGER : SCE_CTRL_LTRIGGER);
  }
  if (!quitting && !drawing && !bulk && !summary && !paused && page != 2 && !manage &&
      !credOpen && ++timer >= 60) {
    e.advance();
    int hit = checkAlerts();
    if (hit >= 0)
      notify(hit);
    if (e.t % 60 == 0)
      checkpoint();
    timer = 0;
    input(0);
  }
  return true;
}

#ifndef HOST_TEST
#if defined(VT_DESKTOP)
std::uint64_t monoMs() { return as_ticks_us() / 1000; }
#else
std::uint64_t monoMs() { return sceKernelGetProcessTimeWide() / 1000; }
#endif
std::uint32_t random32() {
  std::uint8_t b[4] = {};
#if defined(VT_DESKTOP)
  arc4random_buf(b, 4);
#else
  vt::vitaRandom(b, 4);
#endif
  return std::uint32_t(b[0]) | b[1] << 8 | b[2] << 16 | std::uint32_t(b[3]) << 24;
}
int main(int argc, char **argv) {
  (void)argc, (void)argv;
  AsAppConfig cfg{};
  cfg.title = "VitaTrader4";
  cfg.mode = AS_MODE_DUSK;
  cfg.accent = AS_ACCENT_SKY;
  if (!as_app_init(&cfg))
    return 1;
  as_set_confirm_cross(true); // ✕ confirms everywhere, as the hints say
#if !defined(VT_DESKTOP)
  sceIoMkdir("ux0:data/VTRD00001", 0777);
  sceSysmoduleLoadModule(SCE_SYSMODULE_NOTIFICATION_UTIL);
  sceSysmoduleLoadModule(SCE_SYSMODULE_IME);
  credEnv.binding = vt::vitaBinding();
  credEnv.random = vt::vitaRandom;
  vt::Net net(vt::vitaPlatform());
  if (!net.start())
    snprintf(netStatus, sizeof netStatus, "Network unavailable: %s 0x%08X", net.failedStep(),
             unsigned(net.error()));
  const char *ca = "app0:assets/cacert.pem";
  auto linkUp = [&net] { return net.ready() && net.link() == vt::Link::Up; };
#else
  basePath = "vt4-desktop-practice";
  credEnv.path = "vt4-desktop-vault.bin";
  credEnv.tokenPath = "vt4-desktop-token.txt";
  credEnv.binding = {'d', 'e', 's', 'k'};
  credEnv.random = [](std::uint8_t *out, std::size_t n) { arc4random_buf(out, n); return true; };
  curl_global_init(CURL_GLOBAL_DEFAULT);
  snprintf(netStatus, sizeof netStatus, "Desktop preview");
  const char *ca = getenv("VT_CA") ? getenv("VT_CA") : "/usr/local/etc/ca-certificates/cert.pem";
  auto linkUp = [] { return true; };
#endif
  vt::OandaBroker oanda(
      [ca](vt::oanda::Env env, const vt::Secret &token) -> std::unique_ptr<vt::oanda::Transport> {
        auto t = std::make_unique<vt::CurlTransport>(vt::oanda::restHost(env), token, ca);
        if (!t->ready())
          return nullptr;
        return t;
      },
      monoMs, linkUp, random32);
  vt::CtraderBroker ctrader(
      [ca](bool live) -> std::unique_ptr<vt::Socket> {
        auto s = std::make_unique<vt::WsJson>();
        if (!s->open(vt::ctrader::host(live), ca))
          return nullptr;
        return s;
      },
      monoMs, linkUp, random32);
  oandaSession = &oanda;
  ctraderSession = &ctrader;
  broker = &ctrader; // cTrader first: OANDA doesn't take every country
  bool threaded = oanda.start() && ctrader.start();
  storage::Settings prefs{};
  if (storage::load(basePath, e, prefs)) {
    sym = prefs.sym, frame = prefs.frame, zoom = prefs.zoom, style = prefs.style,
    indicator = prefs.indicator, contrast = prefs.contrast, watchMask = prefs.watch;
  } else
    for (int j = 0; j < 345600; j++)
      e.advance();
  applyTheme();
  const char *shot = getenv("VT_SHOT"); // desktop: render one screen to a PNG and exit
#if defined(VT_DESKTOP)
  if (const char *p = getenv("VT_PAGE")) { // which screen to capture
    int n = atoi(p);
    go(n % 6);
    draft = Order{};
    draft.symbol = sym;
    if (n == 6) {
      go(5);
      credOpen = true;
    }
    if (n == 7) {
      go(2);
      field = 5;
      confirm = true;
    }
    if (n == 8)
      indicator = 4; // MACD pane
    if (n == 8)
      go(1);
    if (n == 9 || n == 10)
      go(6);
    if (n == 10) { // a backtest of the trend strategy on the simulator's history
      bot.s.strategy = ea::BollingerReversion, bot.s.maxSpread = 20, bot.s.profile = ea::Moderate;
      startBacktest();
    }
    if (n == 11) { // the instruments sheet
      go(0);
      watchOpen = true;
      watchMask = 0b110000000111;
    }
    if (n == 12) { // History after a few practice trades
      go(4);
      for (int k = 0; k < 6; k++) {
        Order o;
        o.symbol = k % 3 == 2 ? 10 : 0, o.type = k % 2, o.sl = o.tp = 0;
        e.place(o);
        for (int m = 0; m < 40; m++)
          e.advance();
        e.closeAll();
      }
    }
    if (n == 13) { // markets with gold and the Nasdaq on the first page
      go(0);
      watchMask = 0b110000000111;
    }
  }
#endif
  int frames = 0;
  for (unsigned netPoll = 0; as_frame_begin(); netPoll++) {
#if !defined(VT_DESKTOP)
    if (net.ready() && netPoll % 120 == 0) {
      auto link = net.link();
      netLink = link == vt::Link::Up ? 2 : link == vt::Link::Connecting;
      if (link == vt::Link::Up)
        snprintf(netStatus, sizeof netStatus, "Wi-Fi connected  \xc2\xb7  %s", net.address().c_str());
      else
        snprintf(netStatus, sizeof netStatus, "%s",
                 link == vt::Link::Down ? "Wi-Fi off or not connected" : "Wi-Fi connecting");
    }
    pollText();
#endif
    if (!threaded)
      oanda.step(), ctrader.step();
    syncBroker();
    unsigned key = keysFromAstro();
    if (shot)
      key = 0;
    if (!frameLogic(key))
      break;
    screen();
    if (shot && ++frames == 90) {
      as_screenshot(shot);
      break;
    }
    as_frame_end();
    // Key derivation takes a moment, so it runs after "Working" is shown.
    if (cred.work != creds::Screen::Idle)
      creds::perform(cred, credEnv, monoMs());
  }
  oanda.stop();
  ctrader.stop();
  broker = nullptr;
#if !defined(VT_DESKTOP)
  net.shutdown();
  as_app_shutdown();
  sceKernelExitProcess(0);
#else
  as_app_shutdown();
  curl_global_cleanup();
#endif
  return 0;
}
#endif
