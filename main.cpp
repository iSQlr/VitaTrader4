#include "VitaMT4Engine/net.hpp"
#include "VitaMT4Engine/session.hpp"
#include "analysis.hpp"
#include "storage.hpp"
#ifdef HOST_TEST
#include "stubs.hpp"
#else
#include <psp2/ctrl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/notificationutil.h>
#include <psp2/sysmodule.h>
#include <psp2/touch.h>
#include <vita2d.h>
#endif
#include <cstdarg>
#include <cstdio>
using Color = unsigned;
// Colours are ABGR. teal marks rising prices and red falling ones; the
// high-contrast theme swaps them for blue and orange, which stay distinct
// with red-green colour blindness, on a black background.
struct Theme {
  Color white, teal, red, gold, muted, navy, panel, focus;
};
constexpr Theme themes[] = {
    {0xfff3ebe2, 0xffbade35, 0xff8071ff, 0xff50c8ff, 0xffbea591, 0xff26160b,
     0xff40281a, 0xff59412a},
    {0xffffffff, 0xffffa040, 0xff0090ff, 0xff00ffff, 0xffd0d0d0, 0xff000000,
     0xff303030, 0xff806020}};
Color white, teal, red, gold, muted, navy, panel, focus;
int contrast = 0;
void applyTheme() {
  auto &t = themes[contrast];
  white = t.white, teal = t.teal, red = t.red, gold = t.gold, muted = t.muted,
  navy = t.navy, panel = t.panel, focus = t.focus;
#ifndef HOST_TEST
  vita2d_set_clear_color(navy);
#endif
}
vita2d_pgf *font;
static_assert(studyCount - 1 == storage::maxIndicator, "update storage");
char netStatus[80] = "Network not started";
void box(float x, float y, float w, float h, Color c) {
  vita2d_draw_rectangle(x, y, w, h, c);
}
void label(int x, int y, Color color, const char *fmt, ...) {
  char s[160];
  va_list args;
  va_start(args, fmt);
  vsnprintf(s, sizeof s, fmt, args);
  va_end(args);
  vita2d_pgf_draw_text(font, x, y, color, .86f, s);
}
Engine e;
int page = 0, sym = 0, frame = 1, zoom = 60, offset = 0, style = 0,
    indicator = 1, row = 0, field = 0;
bool paused = false, confirm = false, manage = false;
Order draft;
int qty = 1;
const char *notice = "";
const char *tabs[] = {"Quotes",    "Chart",   "Ticket",
                      "Positions", "History", "Accounts"};
int alert = -1;
bool drawing = false;
int tool = 1, cx = 400, cy = 100, anchor = -1, anchorP = 0, price = 0,
    barNo = 0;
bool bulk = false, saveError = false, summary = false;
int selected = -1, scope = 0; // drawing being edited; bulk close scope
const char *basePath = "ux0:data/VTRD00001/practice";
bool checkpoint() {
  saveError =
      !storage::save(basePath, e, {sym, frame, zoom, style, indicator, contrast});
  return !saveError;
}
void go(int p) {
  drawing = false;
  anchor = -1;
  bulk = summary = false;
  page = (p + 6) % 6;
  row = field = 0;
  manage = confirm = false;
  notice = "";
}
void chart() {
  auto &v = e.market[sym].candles[frame];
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
  const Color shades[] = {gold, muted, teal, red};
  auto y = [&](double p) {
    return float((pane ? 340 : 420) -
                 (pane ? 188 : 268) * (p - lo) / (hi - lo));
  };
  label(28, 128, white, "%s     %s     %.5f     -%d bars", names[sym],
        periods[frame], v[end - 1].c / 1e5, offset);
  label(540, 128, teal, "%s   /   %s",
        style == 0   ? "Candles"
        : style == 1 ? "Line"
                     : "Bars",
        studies[indicator]);
  for (int j = 0; j <= 4; j++) {
    int p = lo + (hi - lo) * j / 4;
    box(26, y(p), 800, 1, panel);
    label(839, int(y(p)) + 6, muted, "%.5f", p / 1e5);
  }
  float dx = 800.f / count;
  for (int i = start; i < end; i++) {
    auto b = v[i];
    float x = 26 + dx * (i - start + .5f);
    Color c = b.c >= b.o ? teal : red;
    if (style == 1) {
      if (i > start)
        vita2d_draw_line(x - dx, y(v[i - 1].c), x, y(b.c), teal);
    } else {
      box(x, y(b.h), 1, max(1.f, y(b.l) - y(b.h)), c);
      float top = y(max(b.o, b.c)), h = max(1.f, abs(y(b.o) - y(b.c)));
      if (style == 0 && contrast && b.c < b.o) { // hollow falling candles
        box(x - dx * .32f, top, dx * .64f, 1, c);
        box(x - dx * .32f, top + h - 1, dx * .64f, 1, c);
        box(x - dx * .32f, top, 1, h, c);
        box(x + dx * .32f - 1, top, 1, h, c);
      } else if (style == 0)
        box(x - dx * .32f, top, dx * .64f, h, c);
      else {
        box(x - dx * .3f, y(b.o), dx * .3f, 2, c);
        box(x, y(b.c), dx * .3f, 2, c);
      }
    }
  }
  if (!pane)
    for (auto &t : shown.traces)
      for (int i = start; i < end; i++) {
        double now = t.v[i];
        if (!ind::has(now))
          continue;
        float x = 26 + dx * (i - start + .5f);
        if (t.kind == Plot::Dots) {
          if (now >= lo && now <= hi)
            box(x - 1.5f, y(now) - 1.5f, 3, 3, shades[t.color]);
        } else if (i > start && ind::has(t.v[i - 1]))
          vita2d_draw_line(x - dx, y(clamp(t.v[i - 1], double(lo), double(hi))),
                           x, y(clamp(now, double(lo), double(hi))),
                           shades[t.color]);
      }
  for (auto &o : e.book().orders)
    if (o.symbol == sym) {
      auto line = [&](int price, Color c) {
        if (price >= lo && price <= hi)
          box(26, y(price), 800, 1, c);
      };
      line(o.entry, gold);
      if (o.sl)
        line(o.stop(), red);
      if (o.tp)
        line(o.target(), teal);
    }
  if (pane) {
    // Oscillator pane: y 365 (top) to 420 (bottom).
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
    if (!(low <= high))
      label(28, 400, gold, "More history required");
    else {
      if (high - low < 1e-9)
        low -= 1, high += 1;
      auto sy = [&](double val) {
        return 420.f - float(55 * (val - low) / (high - low));
      };
      for (double l : shown.levels)
        box(26, sy(l), 800, 1, panel);
      char text[64] = "";
      int used = 0;
      for (auto &t : shown.traces) {
        double last = t.v[end - 1];
        for (int i = start; i < end; i++) {
          double now = t.v[i];
          if (!ind::has(now))
            continue;
          float x = 26 + dx * (i - start + .5f);
          if (t.kind == Plot::Histogram) {
            float zero = sy(clamp(0., low, high)), top = sy(now);
            box(x - dx * .3f, min(zero, top), dx * .6f,
                max(1.f, fabsf(zero - top)), now >= 0 ? teal : red);
          } else if (i > start && ind::has(t.v[i - 1]))
            vita2d_draw_line(x - dx, sy(t.v[i - 1]), x, sy(now),
                             shades[t.color]);
        }
        if (t.kind != Plot::Histogram && ind::has(last) && used < 40) {
          int n = snprintf(text + used, sizeof text - used,
                           used ? " / %.2f" : "%.2f", last);
          used = n > 0 ? min(used + n, int(sizeof text) - 1) : used;
        }
      }
      label(830, 396, gold, "%s", text);
    }
  }
  const char *tools[] = {"",          "Level", "Vertical", "Trend",
                         "Rectangle", "Fib",   "Alert"};
  int height = pane ? 188 : 268;
  int first = (e.t - 1) / frames[frame] - int(v.size()) + 1 + start;
  auto &list = e.marks[sym][frame];
  int placing = selected >= 0 ? list[selected].tool : tool;
  if (drawing) {
    cy = clamp(cy, 0, height);
    price = hi - int(double(cy) * (hi - lo) / height);
    barNo = first + min(count - 1, int(cx / dx));
    box(26 + cx, 152, 1, height, white);
    box(26, 152 + cy, 800, 1, white);
    char help[120];
    if (selected >= 0)
      snprintf(help, sizeof help,
               "Editing %s %d   X %s   Triangle delete   Square next   Circle",
               tools[placing], selected + 1, anchor >= 0 ? "finish" : "redraw");
    else
      snprintf(help, sizeof help,
               "%s %.5f   X %s   Triangle tool   Square select   Circle back",
               tools[tool], price / 1e5, anchor >= 0 ? "finish" : "place");
    label(28, 466, *notice ? gold : teal, "%s", *notice ? notice : help);
  }
  auto draw = [&](const Mark &mark, Color c) {
    float x1 = 26 + (mark.a - first + .5f) * dx,
          x2 = 26 + (mark.b - first + .5f) * dx;
    auto hor = [&](double p) {
      if (p >= lo && p <= hi)
        box(26, y(p), 800, 1, c);
    };
    if (mark.tool == 1 || mark.tool == 6)
      hor(mark.p);
    if (mark.tool == 6 && mark.p >= lo && mark.p <= hi)
      label(30, int(y(mark.p)) - 4, c, "ALERT");
    if (mark.tool == 2 && x1 >= 26 && x1 <= 826)
      box(x1, 152, 1, height, c);
    if (mark.tool == 5)
      for (double f : {0., .236, .382, .5, .618, .786, 1., 1.618})
        hor(mark.p + (mark.q - mark.p) * f);
    if (x1 >= 26 && x1 <= 826 && x2 >= 26 && x2 <= 826) {
      float y1 = y(clamp(mark.p, lo, hi)), y2 = y(clamp(mark.q, lo, hi));
      if (mark.tool == 3)
        vita2d_draw_line(x1, y1, x2, y2, c);
      if (mark.tool == 4) {
        box(min(x1, x2), y1, abs(x1 - x2), 1, c);
        box(min(x1, x2), y2, abs(x1 - x2), 1, c);
        box(x1, min(y1, y2), 1, abs(y1 - y2), c);
        box(x2, min(y1, y2), 1, abs(y1 - y2), c);
      }
    }
  };
  for (int k = 0; k < maxMarks; k++)
    if (list[k].tool && !(drawing && k == selected && anchor >= 0))
      draw(list[k], drawing && k == selected ? white : gold);
  if (drawing && anchor >= 0)
    draw({placing, anchor, barNo, anchorP, price}, white);
  if (!drawing)
    label(
        28, 466, muted,
        "Arrows   Pan / zoom      X   Period      Square   Style      Triangle "
        "  Indicator");
}
void screen() {
  auto &b = e.book();
  label(24, 34, teal, "VT4    /    PRACTICE %d", e.account + 1);
  label(320, 34, gold, "SIMULATED    %s",
        paused || drawing || bulk || summary || page == 2 || manage || confirm
            ? "PAUSED"
            : "RUNNING");
  label(680, 34, white, "Equity  $%.2f", e.equity(b) / 100.);
  for (int j = 0; j < 6; j++) {
    box(20 + j * 154, 53, 150, 37, page == j ? focus : panel);
    label(35 + j * 154, 79, page == j ? teal : white, "%s", tabs[j]);
  }
  if (bulk) {
    const char *scopes[] = {
        "Close every position and cancel all pending orders",
        "Close all profitable positions",
        "Close all losing positions",
        "Close and cancel everything on the selected order's symbol"};
    label(50, 200, muted, "Bulk close in practice account %d", e.account + 1);
    for (int i = 0; i < 4; i++) {
      box(40, 222 + i * 44, 860, 38, i == scope ? focus : panel);
      label(56, 248 + i * 44, i == scope ? gold : white, "%s", scopes[i]);
    }
    label(50, 430, white, "Up / Down   Choose      X   Confirm      Circle   Back");
    return;
  }
  if (summary) {
    Summary r(b, e.t);
    label(30, 150, white,
          "Last 100 records    /    %d closed fills    /    Win rate %.1f%%",
          r.trades, 100. * r.wins / max(1, r.trades));
    label(30, 210, teal,
          "Net $%.2f    24 hours $%.2f    7 days $%.2f    30 days $%.2f",
          r.net / 100., r.day / 100., r.week / 100., r.month / 100.);
    long long v = 0, low = 0, high = 0;
    for (auto &h : b.history) {
      v += h.cents;
      low = min(low, v);
      high = max(high, v);
    }
    auto y = [&](long long n) {
      return 410.f - 140.f * (n - low) / max(1LL, high - low);
    };
    int k = 0;
    v = 0;
    float step = 850.f / max(1, int(b.history.size()));
    for (auto &h : b.history) {
      vita2d_draw_line(35 + k * step, y(v), 35 + (k + 1) * step, y(v + h.cents),
                       gold);
      v += h.cents;
      k++;
    }
    label(30, 465, white, "Square   Export CSV     Circle   Back      %s",
          notice);
    return;
  }
  if (page == 0) {
    label(38, 145, muted, "Instrument");
    label(310, 145, muted, "Bid");
    label(510, 145, muted, "Ask");
    label(710, 145, muted, "Spread (pts)");
    for (int i = 0; i < symbolCount; i++) {
      auto &m = e.market[i];
      int y = 182 + i * 34;
      box(24, y - 24, 905, 30, i == sym ? focus : panel);
      label(38, y, white, "%s", names[i]);
      label(310, y, teal, "%.5f", m.bid / 1e5);
      label(510, y, red, "%.5f", m.ask() / 1e5);
      label(730, y, white, "%d", m.spread);
    }
    if (e.used(b)) {
      double ratio = 100. * e.equity(b) / e.used(b);
      label(30, 398, ratio < 100 ? red : teal, "Margin level %.1f%%     %s",
            ratio, ratio < 100 ? "Margin warning" : "");
    }
    label(30, 430, white,
          "Balance   %.2f       Margin   %.2f       Free   %.2f",
          b.balance / 100., e.used(b) / 100., (e.equity(b) - e.used(b)) / 100.);
    label(30, 466, muted,
          "Up / Down   Select       X   Chart       Square   Ticket       "
          "Triangle   Pause / resume");
  } else if (page == 1)
    chart();
  else if (page == 2 || manage) {
    label(30, 137, teal, "%s    %s    #%d", names[draft.symbol],
          types[draft.type], manage ? draft.id : e.nextId);
    label(520, 137, white, "Entry   %.5f",
          (manage ? draft.entry : e.requested(draft)) / 1e5);
    const char *fields[] = {"Order type",           "Volume (lots)",
                            "Entry gap (points)",   "Stop loss (points)",
                            "Take profit (points)", "Submit practice order"};
    const char *edits[] = {"Stop loss (points)", "Take profit (points)",
                           "Save levels", "Close volume (lots)",
                           "Close / cancel order", "Reverse position"};
    for (int i = 0; i < 6; i++) {
      int y = 181 + i * 44;
      box(28, y - 28, 885, 38, field == i ? focus : panel);
      label(44, y, white, "%s", manage ? edits[i] : fields[i]);
      int k = manage ? (i < 2 ? i + 3 : i == 3 ? 6 : 7) : i;
      if (k == 0)
        label(560, y, teal, "%s", types[draft.type]);
      if (k == 1 || k == 6)
        label(560, y, teal, "%.2f", (k == 6 ? qty : draft.size) / 100.);
      if (k == 2 && draft.pending())
        label(560, y, teal, "%d", draft.distance);
      if (k == 3 || k == 4) {
        int d = k == 3 ? draft.sl : draft.tp;
        if (d)
          label(560, y, teal, "%d", d);
        else
          label(560, y, gold, "Off");
      }
    }
    if (!manage) {
      label(30, 426, teal,
            "Square Trail %d pts   Triangle Expiry %d min   Risk $%.2f   R:R "
            "%.2f",
            draft.trail, draft.pending() ? draft.expiry : 0,
            e.toUsd(draft.symbol, 1LL * draft.sl * draft.size) / 100.,
            draft.sl ? double(draft.tp) / draft.sl : 0.);
    }
    label(28, 460, gold, "%s",
          confirm   ? "X   Confirm practice action      Circle   Back"
          : *notice ? notice
                    : "Up / Down   Field      Left / Right   Change      X   "
                      "Action      Circle   Back");
  } else if (page == 3 || page == 4) {
    bool hist = page == 4;
    int n = hist ? b.history.size() : b.orders.size();
    label(30, 134, muted,
          "Ticket      Symbol          Type                 Lots          "
          "Entry             P/L USD         Status");
    if (!n)
      label(30, 218, white,
            "No records yet. Open Ticket to practise placing an order.");
    int first = row / 6 * 6;
    for (int i = first; i < min(n, first + 6); i++) {
      auto *f = hist ? &b.history[n - 1 - i] : nullptr;
      auto &o = hist ? f->order : b.orders[i];
      long long pnl = hist ? f->cents : e.profit(o);
      int y = 179 + (i - first) * 44;
      box(24, y - 28, 910, 38, i == row ? focus : panel);
      label(34, y, white, "%d", o.id);
      label(130, y, white, "%s", names[o.symbol]);
      label(270, y, white, "%s", types[o.type]);
      label(438, y, white, "%.2f", o.size / 100.);
      label(538, y, white, "%.5f", o.entry / 1e5);
      label(687, y, pnl >= 0 ? teal : red, "%.2f", pnl / 100.);
      label(816, y, white, "%s",
            hist          ? f->reason
            : o.pending() ? "Queued"
                          : "Open");
    }
    if (*notice && !hist)
      label(30, 460, gold, "%s", notice);
    else
      label(30, 460, muted, "Up / Down   Browse     %d / %d      %s",
            n ? row + 1 : 0, n,
            hist ? "Triangle   Report" : "X   Manage    Triangle   Bulk close");
  } else {
    for (int i = 0; i < 2; i++) {
      auto &a = e.books[i];
      box(30, 140 + 68 * i, 885, 54, i == e.account ? focus : panel);
      label(45, 175 + i * 68, white,
            "Practice %d      Balance $%.2f       Equity $%.2f       Orders %d",
            i + 1, a.balance / 100., e.equity(a) / 100., int(a.orders.size()));
    }
    label(30, 300, gold,
          "X   Switch practice accounts. Autosaves every 60 updates.");
    label(30, 334, gold, "Square   High-contrast theme: %s",
          contrast ? "On" : "Off");
    label(30, 367, white,
          "Simulated USD accounts   /   1:100 leverage   /   Fixed spreads");
    label(30, 415, muted,
          "%s",vt::availability());
    label(30, 450, muted, "%s", netStatus);
  }
  box(0, 491, 960, 53, panel);
  label(24, 525, white,
        "L / R   Tabs       Select   Chart / draw       Start   Exit");
  if (alert >= 0)
    label(690, 525, gold, "Alert %s", names[alert]);
  else
    label(701, 525, gold, saveError ? "SAVE FAILED" : "OFFLINE ONLY");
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
#ifdef HOST_TEST
  (void)symbol;
#else
  char text[64];
  snprintf(text, sizeof text, "VitaTrader4 practice alert: %s at %.5f",
           names[symbol], e.market[symbol].bid / 1e5);
  SceWChar16 wide[64];
  int i = 0;
  for (; text[i] && i < 63; i++)
    wide[i] = SceWChar16(text[i]);
  wide[i] = 0;
  sceNotificationUtilSendNotification(wide);
#endif
}
void input(unsigned key) {
  if (key)
    alert = -1;
  auto &b = e.book();
  int dx = !!(key & SCE_CTRL_RIGHT) - !!(key & SCE_CTRL_LEFT);
  int dy = !!(key & SCE_CTRL_DOWN) - !!(key & SCE_CTRL_UP);
  bool x = key & SCE_CTRL_CROSS;
  if (bulk) {
    scope = clamp(scope + dy, 0, 3);
    if (x) {
      int symbol = row < int(b.orders.size()) ? b.orders[row].symbol : -1;
      e.closeWhere(Engine::Scope(scope), symbol);
    }
    if (x || (key & SCE_CTRL_CIRCLE))
      go(3);
    return;
  }
  if (summary) {
    if (key & SCE_CTRL_CIRCLE)
      go(4);
#ifndef HOST_TEST
    else if (key & SCE_CTRL_SQUARE)
      notice =
          storage::report(string(basePath) + (e.account ? "2.csv" : "1.csv"), b)
              ? "CSV saved"
              : "Export failed";
#endif
    return;
  }
  if (drawing) {
    if (key)
      notice = "";
    cx = clamp(cx + dx * 6, 0, 799);
    cy = clamp(cy + dy * 2, 0, 268);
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
        list[slot] = {t, anchor < 0 ? barNo : anchor, barNo,
                      anchor < 0 ? price : anchorP, price};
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
    if (page == 1) {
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
      sym = (sym + dy + symbolCount) % symbolCount;
      offset = 0;
    }
    if (x)
      go(1);
    else if (key & SCE_CTRL_SQUARE) {
      draft = Order{};
      draft.symbol = sym;
      go(2);
    } else if (key & SCE_CTRL_TRIANGLE)
      paused = !paused;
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
      if (field == 5 && x)
        confirm = true;
    }
    int f = manage ? field : field - 3;
    if (f == 0 || f == 1) {
      int &value = f == 0 ? draft.sl : draft.tp;
      value = clamp(value + 20 * dx, 0, 5000);
    }
  } else if (page == 3 || page == 4) {
    if (key & SCE_CTRL_TRIANGLE) {
      if (page == 3 && !b.orders.empty()) {
        bulk = true;
        scope = 0;
      }
      if (page == 4)
        summary = true;
      return;
    }
    int n = page == 3 ? b.orders.size() : b.history.size();
    row = clamp(row + dy, 0, max(0, n - 1));
    if (x && page == 3 && n) {
      manage = true;
      draft = b.orders[row];
      qty = draft.size;
      field = 0;
      notice = "";
    }
  } else if (x)
    e.account = 1 - e.account;
  else if (key & SCE_CTRL_SQUARE) {
    contrast = 1 - contrast;
    applyTheme();
  }
}
#ifndef HOST_TEST
int main() {
  vita2d_init();
  font = vita2d_load_default_pgf();
  if (!font) {
    vita2d_fini();
    return 1;
  }
  applyTheme();
  sceIoMkdir("ux0:data/VTRD00001", 0777);
  sceSysmoduleLoadModule(SCE_SYSMODULE_NOTIFICATION_UTIL);
  sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
  sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT,
                           SCE_TOUCH_SAMPLING_STATE_START);
  vt::Net net(vt::vitaPlatform());
  if (!net.start())
    snprintf(netStatus, sizeof netStatus, "Network unavailable: %s 0x%08X",
             net.failedStep(), unsigned(net.error()));
  storage::Settings prefs{};
  if (storage::load(basePath, e, prefs)) {
    sym = prefs.sym;
    frame = prefs.frame;
    zoom = prefs.zoom;
    style = prefs.style;
    indicator = prefs.indicator;
    contrast = prefs.contrast;
    applyTheme();
  } else
    for (int j = 0; j < 345600; j++)
      e.advance();
  unsigned last = 0;
  int timer = 0, held = 0;
  bool quitting = false;
  for (unsigned netPoll = 0;; netPoll++) {
    if (net.ready() && netPoll % 120 == 0) {
      auto link = net.link();
      if (link == vt::Link::Up)
        snprintf(netStatus, sizeof netStatus, "Wi-Fi connected  %s",
                 net.address().c_str());
      else
        snprintf(netStatus, sizeof netStatus, "%s",
                 link == vt::Link::Down ? "Wi-Fi off or not connected"
                                        : "Wi-Fi connecting");
    }
    SceCtrlData pad{};
    sceCtrlPeekBufferPositive(0, &pad, 1);
    static int lastX = -1, lastDist = 0;
    SceTouchData touch{};
    sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1);
    if (!quitting && !confirm && !bulk && !summary && !manage && !drawing &&
        touch.reportNum) {
      int tx = touch.report[0].x / 2, ty = touch.report[0].y / 2;
      if (lastX < 0 && ty >= 53 && ty < 91 && tx >= 20 && tx < 944) {
        go((tx - 20) / 154);
        draft = Order{};
        draft.symbol = sym;
      } else if (page == 0 && lastX < 0 && ty >= 158 && ty < 158 + 34 * symbolCount) {
        sym = (ty - 158) / 34;
        offset = 0;
        go(1);
      } else if (page == 1 && ty > 135) {
        if (touch.reportNum >= 2) {
          int dist = abs(tx - touch.report[1].x / 2);
          if (lastDist && abs(lastDist - dist) > 15) {
            zoom = clamp(zoom + (dist > lastDist ? -6 : 6), 24, 96);
            lastDist = dist;
          }
          if (!lastDist)
            lastDist = dist;
        } else if (lastX >= 0 && abs(lastX - tx) > 3)
          offset = clamp(offset + (tx - lastX) / 4, 0, 512);
      }
      lastX = tx;
    } else
      lastX = -1;
    if (touch.reportNum < 2)
      lastDist = 0;
    if (!quitting && page == 1) {
      if (pad.lx < 60)
        pad.buttons |= SCE_CTRL_LEFT;
      if (pad.lx > 195)
        pad.buttons |= SCE_CTRL_RIGHT;
      if (pad.ry < 60)
        pad.buttons |= SCE_CTRL_UP;
      if (pad.ry > 195)
        pad.buttons |= SCE_CTRL_DOWN;
    }
    unsigned key = pad.buttons & ~last;
    if (pad.buttons == last) {
      if (++held > 22 && held % 5 == 0)
        key |= pad.buttons &
               (SCE_CTRL_UP | SCE_CTRL_DOWN | SCE_CTRL_LEFT | SCE_CTRL_RIGHT);
    } else
      held = 0;
    last = pad.buttons;
    if (quitting) {
      if ((key & SCE_CTRL_CROSS) && checkpoint())
        break;
      if (saveError && (key & SCE_CTRL_SQUARE))
        break;
      if (key & SCE_CTRL_CIRCLE)
        quitting = false;
    } else if (key & SCE_CTRL_START)
      quitting = true;
    else if (key)
      input(key);
    if (!quitting && !drawing && !bulk && !summary && !paused && page != 2 &&
        !manage && ++timer >= 60) {
      e.advance();
      int hit = checkAlerts();
      if (hit >= 0)
        notify(hit);
      if (e.t % 60 == 0)
        checkpoint();
      timer = 0;
      input(0);
    }
    vita2d_start_drawing();
    vita2d_clear_screen();
    if (quitting)
      label(90, 268, gold,
            saveError ? "Save failed. X retry / Square discard / Circle resume"
                      : "Save and exit?    X   Save        Circle   Resume");
    else
      screen();
    vita2d_end_drawing();
    vita2d_swap_buffers();
  }
  vita2d_wait_rendering_done();
  vita2d_free_pgf(font);
  vita2d_fini();
  net.shutdown();
  sceKernelExitProcess(0);
}
#endif
