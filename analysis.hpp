#pragma once
#include "engine.hpp"
// Indicator values are in price units (1e-5) or the study's own scale.
// NaN marks bars without enough history. Indices 0-6 keep their saved meaning.
inline const char *studies[] = {
    "None",          "SMA 20",      "Bands 20, 2",  "RSI 14",
    "MACD 12/26/9",  "ATR 14",      "Stoch 14/3/3", "EMA 20",
    "Parabolic SAR", "CCI 20",      "Williams %R 14", "Momentum 14"};
constexpr int studyCount = sizeof studies / sizeof *studies;
namespace ind {
using Series = vector<double>;
constexpr double none = NAN;
inline bool has(double x) { return !std::isnan(x); }
inline Series closes(const vector<Bar> &v) {
  Series s(v.size());
  for (size_t i = 0; i < v.size(); i++)
    s[i] = v[i].c;
  return s;
}
inline Series sma(const Series &x, int n) {
  Series out(x.size(), none);
  double sum = 0;
  int run = 0; // consecutive finite inputs
  for (size_t i = 0; i < x.size(); i++) {
    if (!has(x[i])) {
      sum = 0, run = 0;
      continue;
    }
    sum += x[i];
    if (++run > n)
      sum -= x[i - n];
    if (run >= n)
      out[i] = sum / n;
  }
  return out;
}
// Seeded with the SMA of the first n finite values.
inline Series ema(const Series &x, int n) {
  Series out(x.size(), none), seed = sma(x, n);
  double k = 2. / (n + 1), e = none;
  for (size_t i = 0; i < x.size(); i++) {
    if (!has(x[i]))
      continue;
    e = has(e) ? e + (x[i] - e) * k : seed[i];
    out[i] = e;
  }
  return out;
}
// Wilder smoothing, seeded with the SMA of the first n values.
inline Series wilder(const Series &x, int n) {
  Series out(x.size(), none), seed = sma(x, n);
  double w = none;
  for (size_t i = 0; i < x.size(); i++) {
    if (!has(x[i]))
      continue;
    w = has(w) ? (w * (n - 1) + x[i]) / n : seed[i];
    out[i] = w;
  }
  return out;
}
struct Bands {
  Series mid, up, lo;
};
inline Bands bands(const vector<Bar> &v, int n, double k) {
  auto c = closes(v);
  Bands b{sma(c, n), Series(v.size(), none), Series(v.size(), none)};
  for (size_t i = 0; i < v.size(); i++)
    if (has(b.mid[i])) {
      double sq = 0;
      for (size_t j = i + 1 - n; j <= i; j++)
        sq += (c[j] - b.mid[i]) * (c[j] - b.mid[i]);
      double d = k * sqrt(sq / n); // population deviation, as in MT4
      b.up[i] = b.mid[i] + d, b.lo[i] = b.mid[i] - d;
    }
  return b;
}
inline Series rsi(const vector<Bar> &v, int n) {
  Series gain(v.size(), none), loss(v.size(), none), out(v.size(), none);
  for (size_t i = 1; i < v.size(); i++) {
    gain[i] = max(0, v[i].c - v[i - 1].c);
    loss[i] = max(0, v[i - 1].c - v[i].c);
  }
  auto g = wilder(gain, n), l = wilder(loss, n);
  for (size_t i = 0; i < v.size(); i++)
    if (has(g[i]))
      out[i] = g[i] + l[i] > 0 ? 100 * g[i] / (g[i] + l[i]) : 50;
  return out;
}
struct Macd {
  Series line, signal, hist;
};
inline Macd macd(const vector<Bar> &v, int fast, int slow, int sig) {
  auto c = closes(v);
  auto f = ema(c, fast), s = ema(c, slow);
  Macd m{Series(v.size(), none), {}, Series(v.size(), none)};
  for (size_t i = 0; i < v.size(); i++)
    if (has(s[i]))
      m.line[i] = f[i] - s[i];
  m.signal = ema(m.line, sig);
  for (size_t i = 0; i < v.size(); i++)
    if (has(m.signal[i]))
      m.hist[i] = m.line[i] - m.signal[i];
  return m;
}
inline Series atr(const vector<Bar> &v, int n) {
  Series tr(v.size());
  for (size_t i = 0; i < v.size(); i++)
    tr[i] = i ? max(v[i].h, v[i - 1].c) - min(v[i].l, v[i - 1].c)
              : v[i].h - v[i].l;
  return wilder(tr, n);
}
// Wilder's ADX: +DI/-DI from directional movement over Wilder-smoothed true
// range, DX = 100 |+DI - -DI| / (+DI + -DI), ADX = Wilder average of DX.
inline Series adx(const vector<Bar> &v, int n) {
  Series tr(v.size(), none), up(v.size(), none), dn(v.size(), none);
  for (size_t i = 1; i < v.size(); i++) {
    tr[i] = max(v[i].h, v[i - 1].c) - min(v[i].l, v[i - 1].c);
    double u = v[i].h - v[i - 1].h, d = v[i - 1].l - v[i].l;
    up[i] = u > d && u > 0 ? u : 0;
    dn[i] = d > u && d > 0 ? d : 0;
  }
  auto t = wilder(tr, n), p = wilder(up, n), m = wilder(dn, n);
  Series dx(v.size(), none);
  for (size_t i = 0; i < v.size(); i++)
    if (has(t[i]) && t[i] > 0) {
      double pdi = 100 * p[i] / t[i], mdi = 100 * m[i] / t[i];
      dx[i] = pdi + mdi > 0 ? 100 * fabs(pdi - mdi) / (pdi + mdi) : 0;
    }
  return wilder(dx, n);
}
struct Stoch {
  Series k, d;
};
// %K over n bars, smoothed over `slow` bars, %D = SMA(%K, d).
inline Stoch stochastic(const vector<Bar> &v, int n, int slow, int d) {
  Series up(v.size(), none), range(v.size(), none);
  for (size_t i = n - 1; i < v.size(); i++) {
    int h = v[i].h, l = v[i].l;
    for (size_t j = i + 1 - n; j < i; j++)
      h = max(h, v[j].h), l = min(l, v[j].l);
    up[i] = v[i].c - l, range[i] = h - l;
  }
  auto a = sma(up, slow), b = sma(range, slow);
  Stoch s{Series(v.size(), none), {}};
  for (size_t i = 0; i < v.size(); i++)
    if (has(a[i]))
      s.k[i] = b[i] > 0 ? 100 * a[i] / b[i] : 50;
  s.d = sma(s.k, d);
  return s;
}
inline Series cci(const vector<Bar> &v, int n) {
  Series tp(v.size()), out(v.size(), none);
  for (size_t i = 0; i < v.size(); i++)
    tp[i] = (v[i].h + v[i].l + v[i].c) / 3.;
  auto avg = sma(tp, n);
  for (size_t i = 0; i < v.size(); i++)
    if (has(avg[i])) {
      double dev = 0;
      for (size_t j = i + 1 - n; j <= i; j++)
        dev += fabs(tp[j] - avg[i]);
      dev /= n;
      out[i] = dev > 0 ? (tp[i] - avg[i]) / (0.015 * dev) : 0;
    }
  return out;
}
inline Series williams(const vector<Bar> &v, int n) {
  Series out(v.size(), none);
  for (size_t i = n - 1; i < v.size(); i++) {
    int h = v[i].h, l = v[i].l;
    for (size_t j = i + 1 - n; j < i; j++)
      h = max(h, v[j].h), l = min(l, v[j].l);
    out[i] = h > l ? -100. * (h - v[i].c) / (h - l) : -50;
  }
  return out;
}
// MT4 convention: 100 * close / close n bars ago.
inline Series momentum(const vector<Bar> &v, int n) {
  Series out(v.size(), none);
  for (size_t i = n; i < v.size(); i++)
    if (v[i - n].c > 0)
      out[i] = 100. * v[i].c / v[i - n].c;
  return out;
}
inline Series sar(const vector<Bar> &v, double step, double cap) {
  Series out(v.size(), none);
  if (v.size() < 2)
    return out;
  bool up = v[1].c >= v[0].c;
  double s = up ? v[0].l : v[0].h, ep = up ? v[1].h : v[1].l, af = step;
  out[1] = s;
  for (size_t i = 2; i < v.size(); i++) {
    s += af * (ep - s);
    // SAR may not enter the previous two bars' range.
    s = up ? min({s, double(v[i - 1].l), double(v[i - 2].l)})
           : max({s, double(v[i - 1].h), double(v[i - 2].h)});
    if (up ? v[i].l < s : v[i].h > s) { // reversal
      up = !up;
      s = ep;
      ep = up ? v[i].h : v[i].l;
      af = step;
    } else if (up ? v[i].h > ep : v[i].l < ep) {
      ep = up ? v[i].h : v[i].l;
      af = min(cap, af + step);
    }
    out[i] = s;
  }
  return out;
}
} // namespace ind

// What the chart draws for a study.
struct Plot {
  enum Kind { Line, Histogram, Dots };
  struct Trace {
    ind::Series v;
    int color; // 0 primary, 1 secondary, 2 rising, 3 falling
    Kind kind;
  };
  bool overlay = true;
  double lo = NAN, hi = NAN; // fixed pane range; NaN means fit to view
  vector<double> levels;
  vector<Trace> traces;
};
inline Plot plot(const vector<Bar> &v, int mode) {
  Plot p;
  auto line = [&](ind::Series s, int c = 0, Plot::Kind k = Plot::Line) {
    p.traces.push_back({std::move(s), c, k});
  };
  switch (mode) {
  case 1:
    line(ind::sma(ind::closes(v), 20));
    break;
  case 2: {
    auto b = ind::bands(v, 20, 2);
    line(b.mid), line(b.up, 1), line(b.lo, 1);
    break;
  }
  case 7:
    line(ind::ema(ind::closes(v), 20));
    break;
  case 8:
    line(ind::sar(v, .02, .2), 0, Plot::Dots);
    break;
  default:
    p.overlay = mode == 0;
  }
  if (p.overlay)
    return p;
  switch (mode) {
  case 3:
    p.lo = 0, p.hi = 100, p.levels = {30, 70};
    line(ind::rsi(v, 14));
    break;
  case 4: {
    auto m = ind::macd(v, 12, 26, 9);
    p.levels = {0};
    line(m.hist, 2, Plot::Histogram), line(m.line), line(m.signal, 1);
    break;
  }
  case 5:
    line(ind::atr(v, 14));
    break;
  case 6: {
    auto s = ind::stochastic(v, 14, 3, 3);
    p.lo = 0, p.hi = 100, p.levels = {20, 80};
    line(s.k), line(s.d, 1);
    break;
  }
  case 9:
    p.levels = {-100, 0, 100};
    line(ind::cci(v, 20));
    break;
  case 10:
    p.lo = -100, p.hi = 0, p.levels = {-80, -20};
    line(ind::williams(v, 14));
    break;
  case 11:
    p.levels = {100};
    line(ind::momentum(v, 14));
    break;
  }
  return p;
}
// Primary series of a study (kept for tests and exports).
inline vector<double> study(const vector<Bar> &v, int mode) {
  auto p = plot(v, mode);
  for (auto &t : p.traces)
    if (t.kind != Plot::Histogram)
      return t.v;
  return vector<double>(v.size(), ind::none);
}
struct Summary {
  int wins = 0, trades = 0;
  long long net = 0, day = 0, week = 0, month = 0;
  Summary(const Book &b, int now) {
    for (auto &h : b.history)
      if (!h.order.pending()) {
        int age = now - h.order.closed;
        trades++;
        wins += h.cents > 0;
        net += h.cents;
        if (age < 1440)
          day += h.cents;
        if (age < 10080)
          week += h.cents;
        if (age < 43200)
          month += h.cents;
      }
  }
};
