#pragma once
#include "engine.hpp"
#include <cstdio>
#include <cstring>
#include <string>
namespace storage {
constexpr int maxIndicator = 11; // last index in analysis.hpp studies[]
struct Settings {
  int sym, frame, zoom, style, indicator, contrast;
  unsigned watch = allSymbols; // bit per symbol shown on Markets
  static constexpr unsigned allSymbols = (1u << symbolCount) - 1;
};
struct SettingsV4 {
  int sym, frame, zoom, style, indicator, contrast;
};
struct SettingsV3 {
  int sym, frame, zoom, style, indicator;
};
constexpr unsigned magicV3 = 0x56543403, magicV4 = 0x56543404, magicV5 = 0x56543405;
inline const char *reasons[] = {"SL",  "TP",    "Manual",  "Cancel",  "Margin",
                                "All", "Trail", "Expired", "StopOut", "Other"};
struct DiskFill {
  Order order;
  int price;
  long long cents;
  int reason;
};
struct DiskBookV4 {
  long long balance;
  int n, h;
  Order orders[32];
  DiskFill history[100];
};
struct DiskBook {
  long long balance;
  int n, h;
  Order orders[32];
  DiskFill history[100];
  long long deposit, realized;
  int leverage;
};
// Version 0.5-0.8 layout: six symbols.
struct SnapshotV4 {
  unsigned magic, seq;
  SettingsV4 prefs;
  Mark marks[6][9][maxMarks];
  int t, account, nextId;
  unsigned seeds[6];
  int prices[6], counts[6][9];
  Bar bars[6][9][512];
  DiskBookV4 books[2];
};
struct Snapshot {
  unsigned magic, seq;
  Settings prefs;
  Mark marks[symbolCount][9][maxMarks];
  int t, account, nextId;
  unsigned seeds[symbolCount];
  int prices[symbolCount], counts[symbolCount][9];
  Bar bars[symbolCount][9][512];
  DiskBook books[2];
};
// Version 0.3/0.4 layout: three symbols, one drawing per chart.
struct SnapshotV3 {
  unsigned magic, seq;
  SettingsV3 prefs;
  Mark marks[3][9];
  int t, account, nextId;
  unsigned seeds[3];
  int prices[3], counts[3][9];
  Bar bars[3][9][512];
  DiskBookV4 books[2];
};
inline Snapshot data;
inline SnapshotV4 v4;
inline SnapshotV3 old;
inline unsigned seq = 0;
template <class T> unsigned checksum(const T &v) {
  unsigned h = 2166136261u;
  auto *p = reinterpret_cast<const unsigned char *>(&v);
  for (size_t i = 0; i < sizeof v; i++)
    h = (h ^ p[i]) * 16777619u;
  return h;
}
inline unsigned checksum() { return checksum(data); }
template <class T> bool readExact(const char *path, T &v) {
  auto *f = fopen(path, "rb");
  if (!f)
    return false;
  unsigned crc;
  bool ok = fread(&v, sizeof v, 1, f) == 1 && fread(&crc, sizeof crc, 1, f) == 1 &&
            fgetc(f) == EOF && checksum(v) == crc;
  fclose(f);
  return ok;
}
// Fills `v4` from a version 3 save. New symbols start from fresh history.
inline void upgrade() {
  Engine fresh;
  v4 = {};
  v4.magic = magicV4;
  v4.seq = old.seq;
  auto &p = old.prefs;
  v4.prefs = {p.sym, p.frame, p.zoom, p.style, p.indicator, 0};
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 9; j++)
      v4.marks[i][j][0] = old.marks[i][j];
  v4.t = old.t;
  v4.account = old.account;
  v4.nextId = old.nextId;
  for (int i = 0; i < 6; i++) {
    bool had = i < 3;
    v4.seeds[i] = had ? old.seeds[i] : fresh.market[i].seed;
    v4.prices[i] = had ? old.prices[i] : fresh.market[i].bid;
    for (int j = 0; j < 9; j++) {
      int n = had ? old.counts[i][j] : 1;
      v4.counts[i][j] = n;
      if (had)
        copy(old.bars[i][j], old.bars[i][j] + n, v4.bars[i][j]);
      else
        v4.bars[i][j][0] = {v4.prices[i], v4.prices[i], v4.prices[i], v4.prices[i]};
    }
  }
  memcpy(v4.books, old.books, sizeof v4.books);
}
// Fills `data` from a version 4 save (0.5-0.8): six symbols keep their
// history, the new ones start fresh, accounts get their deposit and 1:100.
inline void upgradeV4() {
  Engine fresh;
  data = {};
  data.magic = magicV5;
  data.seq = v4.seq;
  auto &p = v4.prefs;
  data.prefs = {p.sym, p.frame, p.zoom, p.style, p.indicator, p.contrast, Settings::allSymbols};
  for (int i = 0; i < 6; i++)
    memcpy(data.marks[i], v4.marks[i], sizeof v4.marks[i]);
  data.t = v4.t;
  data.account = v4.account;
  data.nextId = v4.nextId;
  for (int i = 0; i < symbolCount; i++) {
    bool had = i < 6;
    data.seeds[i] = had ? v4.seeds[i] : fresh.market[i].seed;
    data.prices[i] = had ? v4.prices[i] : fresh.market[i].bid;
    for (int j = 0; j < 9; j++) {
      int n = had ? v4.counts[i][j] : 1;
      data.counts[i][j] = n;
      if (had)
        copy(v4.bars[i][j], v4.bars[i][j] + n, data.bars[i][j]);
      else
        data.bars[i][j][0] = {data.prices[i], data.prices[i], data.prices[i], data.prices[i]};
    }
  }
  for (int b = 0; b < 2; b++) {
    auto &from = v4.books[b];
    auto &to = data.books[b];
    to.balance = from.balance, to.n = from.n, to.h = from.h;
    memcpy(to.orders, from.orders, sizeof to.orders);
    memcpy(to.history, from.history, sizeof to.history);
    to.deposit = 1000000, to.leverage = 100, to.realized = 0;
    for (int k = 0; k < from.h; k++)
      to.realized += from.history[k].cents;
  }
}
inline bool valid(Order o) {
  return o.symbol >= 0 && o.symbol < symbolCount && o.type >= 0 && o.type < 6 &&
         o.size > 0 && o.size <= 100 && o.entry > 0 && o.entry < 4 * specs[o.symbol].start &&
         o.sl >= -5000 && o.sl <= 5000 && o.tp >= 0 && o.tp <= 5000 && o.id > 0 &&
         o.id < data.nextId;
}
inline bool readSlot(const char *path) {
  bool ok = readExact(path, data) && data.magic == magicV5;
  if (!ok && readExact(path, old) && old.magic == magicV3) {
    upgrade();
    upgradeV4();
    ok = true;
  }
  if (!ok && readExact(path, v4) && v4.magic == magicV4) {
    upgradeV4();
    ok = true;
  }
  auto p = data.prefs;
  if (!ok || data.t < 1 || data.t > 1500000000 ||
      data.account < 0 || data.account > 1 || data.nextId < 1 ||
      data.nextId > 1000000000 || p.sym < 0 || p.sym >= symbolCount ||
      p.frame < 0 || p.frame > 8 || p.zoom < 24 || p.zoom > 96 || p.style < 0 ||
      p.style > 2 || p.indicator < 0 || p.indicator > maxIndicator ||
      p.contrast < 0 || p.contrast > 1 || (p.watch & ~Settings::allSymbols) || !p.watch)
    return false;
  for (auto &per : data.marks)
    for (auto &list : per)
      for (auto &m : list)
        if (m.tool < 0 || m.tool > 6)
          return false;
  for (auto &b : data.books) {
    if (b.n < 0 || b.n > 32 || b.h < 0 || b.h > 100 ||
        b.balance > 1000000000000LL || b.balance < -1000000000000LL || b.deposit < 1 ||
        b.deposit > 1000000000000LL || b.leverage < 1 || b.leverage > 1000)
      return false;
    for (int j = 0; j < b.n; j++)
      if (!valid(b.orders[j]))
        return false;
    for (int j = 0; j < b.h; j++)
      if (!valid(b.history[j].order) || b.history[j].reason < 0 ||
          b.history[j].reason >= 10)
        return false;
  }
  for (int i = 0; i < symbolCount; i++)
    for (int j = 0; j < 9; j++) {
      int n = data.counts[i][j];
      if (n < 1 || n > 512 || data.bars[i][j][n - 1].c != data.prices[i])
        return false;
      for (int k = 0; k < n; k++) {
        auto b = data.bars[i][j][k];
        if (b.l < 1 || b.h > 4 * specs[i].start || min(b.o, b.c) < b.l ||
            max(b.o, b.c) > b.h)
          return false;
      }
    }
  return true;
}
inline bool save(const string &base, const Engine &e, Settings prefs) {
  data.magic = magicV5;
  data.seq = seq + 1;
  data.prefs = prefs;
  memcpy(data.marks, e.marks, sizeof data.marks);
  data.account = e.account;
  data.t = e.t;
  data.nextId = e.nextId;
  for (int i = 0; i < symbolCount; i++) {
    auto &m = e.market[i];
    data.seeds[i] = m.seed;
    data.prices[i] = m.bid;
    for (int j = 0; j < 9; j++) {
      auto &v = m.candles[j];
      data.counts[i][j] = v.size();
      copy(v.begin(), v.end(), data.bars[i][j]);
    }
  }
  for (int i = 0; i < 2; i++) {
    auto &b = e.books[i];
    auto &d = data.books[i];
    d.balance = b.balance;
    d.deposit = b.deposit, d.realized = b.realized, d.leverage = b.leverage;
    d.n = b.orders.size();
    d.h = b.history.size();
    copy(b.orders.begin(), b.orders.end(), d.orders);
    for (int j = 0; j < d.h; j++) {
      auto &h = b.history[j];
      int r = 0;
      while (r < 9 && strcmp(h.reason, reasons[r]))
        r++;
      d.history[j] = {h.order, h.price, h.cents, r};
    }
  }
  auto path = base + (data.seq % 2 ? ".a" : ".b");
  auto *f = fopen(path.c_str(), "wb");
  if (!f)
    return false;
  unsigned crc = checksum();
  bool ok = fwrite(&data, sizeof data, 1, f) == 1 &&
            fwrite(&crc, sizeof crc, 1, f) == 1;
  if (fclose(f) || !ok)
    return false;
  seq = data.seq;
  return true;
}
inline bool load(const string &base, Engine &e, Settings &p) {
  seq = 0;
  auto a = base + ".a", b = base + ".b";
  if (readSlot(a.c_str()))
    seq = data.seq;
  if (!readSlot(b.c_str()) || data.seq < seq) {
    if (!seq || !readSlot(a.c_str()))
      return false;
  }
  seq = data.seq;
  p = data.prefs;
  memcpy(e.marks, data.marks, sizeof e.marks);
  e.t = data.t;
  e.account = data.account;
  e.nextId = data.nextId;
  for (int i = 0; i < symbolCount; i++) {
    auto &m = e.market[i];
    m.seed = data.seeds[i];
    m.bid = data.prices[i];
    m.low = min(m.low, m.bid), m.high = max(m.high, m.bid); // older saves walked further
    for (int j = 0; j < 9; j++) {
      auto first = data.bars[i][j];
      m.candles[j].assign(first, first + data.counts[i][j]);
    }
  }
  for (int i = 0; i < 2; i++) {
    auto &book = e.books[i];
    auto &d = data.books[i];
    book.balance = d.balance;
    book.deposit = d.deposit, book.realized = d.realized, book.leverage = d.leverage;
    book.orders.assign(d.orders, d.orders + d.n);
    book.history.clear();
    for (int j = 0; j < d.h; j++) {
      auto &h = d.history[j];
      book.history.push_back({h.order, h.price, h.cents, reasons[h.reason]});
    }
  }
  return true;
}
inline bool report(const string &path, const Book &b) {
  auto *f = fopen(path.c_str(), "w");
  if (!f)
    return false;
  fprintf(f, "ticket,symbol,type,lots,entry,exit,pnl_usd,reason,minute\n");
  for (auto &h : b.history) {
    auto &o = h.order;
    int dg = specs[o.symbol].digits;
    double unit = double(pow10(dg));
    fprintf(f, "%d,%s,%s,%.2f,%.*f,%.*f,%.2f,%s,%d\n", o.id, names[o.symbol], types[o.type],
            o.size / 100., dg, o.entry / unit, dg, h.price / unit, h.cents / 100., h.reason, o.closed);
  }
  bool ok = !ferror(f);
  return fclose(f) == 0 && ok;
}
} // namespace storage
