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
#include <psp2/touch.h>
#include <vita2d.h>
#endif
#include <cstdarg>
#include <cstdio>
using Color = unsigned;
constexpr Color white = 0xfff3ebe2, teal = 0xffbade35, red = 0xff8071ff,
                gold = 0xff50c8ff, muted = 0xffbea591, navy = 0xff26160b,
                panel = 0xff40281a, focus = 0xff59412a;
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
const char *basePath = "ux0:data/VTRD00001/practice";
bool checkpoint() {
  saveError = !storage::save(basePath, e, {sym, frame, zoom, style, indicator});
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
      if (style == 0)
        box(x - dx * .32f, y(max(b.o, b.c)), dx * .64f,
            max(1.f, abs(y(b.o) - y(b.c))), c);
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
  auto mark = e.marks[sym][frame];
  if (drawing) {
    cy = clamp(cy, 0, height);
    price = hi - int(double(cy) * (hi - lo) / height);
    barNo = first + min(count - 1, int(cx / dx));
    box(26 + cx, 152, 1, height, white);
    box(26, 152 + cy, 800, 1, white);
    if (anchor >= 0)
      mark = {tool, anchor, barNo, anchorP, price};
    label(28, 466, teal,
          "%s  %.5f    X %s    Triangle tool    Square clear    Circle back",
          tools[tool], price / 1e5, anchor >= 0 ? "finish" : "place");
  }
  if (mark.tool) {
    float x1 = 26 + (mark.a - first + .5f) * dx,
          x2 = 26 + (mark.b - first + .5f) * dx;
    auto hor = [&](double p) {
      if (p >= lo && p <= hi)
        box(26, y(p), 800, 1, gold);
    };
    if (mark.tool == 1 || mark.tool == 6)
      hor(mark.p);
    if (mark.tool == 2 && x1 >= 26 && x1 <= 826)
      box(x1, 152, 1, height, gold);
    if (mark.tool == 5)
      for (double f : {0., .236, .382, .5, .618, .786, 1., 1.618})
        hor(mark.p + (mark.q - mark.p) * f);
    if (x1 >= 26 && x1 <= 826 && x2 >= 26 && x2 <= 826) {
      float y1 = y(clamp(mark.p, lo, hi)), y2 = y(clamp(mark.q, lo, hi));
      if (mark.tool == 3)
        vita2d_draw_line(x1, y1, x2, y2, gold);
      if (mark.tool == 4) {
        box(min(x1, x2), y1, abs(x1 - x2), 1, gold);
        box(min(x1, x2), y2, abs(x1 - x2), 1, gold);
        box(x1, min(y1, y2), 1, abs(y1 - y2), gold);
        box(x2, min(y1, y2), 1, abs(y1 - y2), gold);
      }
    }
  }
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
    label(50, 230, gold,
          "Close every practice position and cancel all pending orders?");
    label(50, 290, white, "X   Confirm      Circle   Back");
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
    for (int i = 0; i < 3; i++) {
      auto &m = e.market[i];
      int y = 199 + i * 63;
      box(24, y - 36, 905, 54, i == sym ? focus : panel);
      label(38, y, white, "%s", names[i]);
      label(310, y, teal, "%.5f", m.bid / 1e5);
      label(510, y, red, "%.5f", m.ask() / 1e5);
      label(730, y, white, "%d", m.spread);
    }
    if (e.used(b)) {
      double ratio = 100. * e.equity(b) / e.used(b);
      label(30, 366, ratio < 100 ? red : teal, "Margin level %.1f%%     %s",
            ratio, ratio < 100 ? "Margin warning" : "");
    }
    label(30, 398, white,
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
                           "Close / cancel order"};
    for (int i = 0; i < (manage ? 5 : 6); i++) {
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
            draft.sl * draft.size / 100.,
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
    label(30, 460, muted, "Up / Down   Browse     %d / %d      %s",
          n ? row + 1 : 0, n,
          hist ? "Triangle   Report" : "X   Manage    Triangle   Close all");
  } else {
    for (int i = 0; i < 2; i++) {
      auto &a = e.books[i];
      box(30, 140 + 68 * i, 885, 54, i == e.account ? focus : panel);
      label(45, 175 + i * 68, white,
            "Practice %d      Balance $%.2f       Equity $%.2f       Orders %d",
            i + 1, a.balance / 100., e.equity(a) / 100., int(a.orders.size()));
    }
    label(30, 320, gold,
          "X   Switch practice accounts. Autosaves every 60 updates.");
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
void input(unsigned key) {
  if (key)
    alert = -1;
  auto &b = e.book();
  int dx = !!(key & SCE_CTRL_RIGHT) - !!(key & SCE_CTRL_LEFT);
  int dy = !!(key & SCE_CTRL_DOWN) - !!(key & SCE_CTRL_UP);
  bool x = key & SCE_CTRL_CROSS;
  if (bulk) {
    if (x)
      e.closeAll();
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
    cx = clamp(cx + dx * 6, 0, 799);
    cy = clamp(cy + dy * 2, 0, 268);
    if (key & SCE_CTRL_TRIANGLE) {
      tool = tool % 6 + 1;
      anchor = -1;
    }
    if (key & SCE_CTRL_SQUARE) {
      e.marks[sym][frame] = {};
      anchor = -1;
    }
    if (key & (SCE_CTRL_CIRCLE | SCE_CTRL_SELECT)) {
      drawing = false;
      anchor = -1;
    } else if (x) {
      if (tool >= 3 && tool <= 5 && anchor < 0) {
        anchor = barNo;
        anchorP = price;
      } else {
        e.marks[sym][frame] = {tool, anchor < 0 ? barNo : anchor, barNo,
                               anchor < 0 ? price : anchorP, price};
        drawing = false;
        anchor = -1;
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
      sym = (sym + dy + 3) % 3;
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
    int n = manage ? 5 : 6;
    field = (field + dy + n) % n;
    if (manage) {
      if (field == 3 && !draft.pending())
        qty = clamp(qty + dx, 1, draft.size);
      if (x && (field == 2 || field == 4))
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
      if (page == 3 && !b.orders.empty())
        bulk = true;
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
}
#ifndef HOST_TEST
int main() {
  vita2d_init();
  font = vita2d_load_default_pgf();
  if (!font) {
    vita2d_fini();
    return 1;
  }
  vita2d_set_clear_color(navy);
  sceIoMkdir("ux0:data/VTRD00001", 0777);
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
      } else if (page == 0 && lastX < 0 && ty >= 163 && ty < 352) {
        sym = (ty - 163) / 63;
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
      for (int j = 0; j < 3; j++) {
        auto b = e.market[j].candles[0].back();
        for (auto &m : e.marks[j])
          if (m.tool == 6 && m.p >= b.l && m.p <= b.h) {
            alert = j;
            m = {};
          }
      }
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
