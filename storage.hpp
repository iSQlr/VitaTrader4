#pragma once
#include "engine.hpp"
#include <cstdio>
#include <cstring>
#include <string>
namespace storage {
constexpr int maxIndicator = 11; // last index in analysis.hpp studies[]
struct Settings {
  int sym, frame, zoom, style, indicator;
};
inline const char *reasons[] = {"SL",  "TP",    "Manual",  "Cancel",  "Margin",
                                "All", "Trail", "Expired", "StopOut", "Other"};
struct DiskFill {
  Order order;
  int price;
  long long cents;
  int reason;
};
struct DiskBook {
  long long balance;
  int n, h;
  Order orders[32];
  DiskFill history[100];
};
struct Snapshot {
  unsigned magic, seq;
  Settings prefs;
  Mark marks[3][9];
  int t, account, nextId;
  unsigned seeds[3];
  int prices[3], counts[3][9];
  Bar bars[3][9][512];
  DiskBook books[2];
};
inline Snapshot data;
inline unsigned seq = 0;
inline unsigned checksum() {
  unsigned h = 2166136261u;
  auto *p = reinterpret_cast<const unsigned char *>(&data);
  for (size_t i = 0; i < sizeof data; i++)
    h = (h ^ p[i]) * 16777619u;
  return h;
}
inline bool valid(Order o) {
  return o.symbol >= 0 && o.symbol < 3 && o.type >= 0 && o.type < 6 &&
         o.size > 0 && o.size <= 100 && o.entry > 0 && o.entry < 220000 &&
         o.sl >= 0 && o.sl <= 5000 && o.tp >= 0 && o.tp <= 5000 && o.id > 0 &&
         o.id < data.nextId;
}
inline bool readSlot(const char *path) {
  auto *f = fopen(path, "rb");
  if (!f)
    return false;
  unsigned crc;
  bool ok = fread(&data, sizeof data, 1, f) == 1 &&
            fread(&crc, sizeof crc, 1, f) == 1 && checksum() == crc;
  fclose(f);
  auto p = data.prefs;
  if (!ok || data.magic != 0x56543403 || data.t < 1 || data.t > 1500000000 ||
      data.account < 0 || data.account > 1 || data.nextId < 1 ||
      data.nextId > 1000000000 || p.sym < 0 || p.sym > 2 || p.frame < 0 ||
      p.frame > 8 || p.zoom < 24 || p.zoom > 96 || p.style < 0 || p.style > 2 ||
      p.indicator < 0 || p.indicator > maxIndicator)
    return false;
  for (auto &b : data.books) {
    if (b.n < 0 || b.n > 32 || b.h < 0 || b.h > 100 ||
        b.balance > 1000000000000LL || b.balance < -1000000000000LL)
      return false;
    for (int j = 0; j < b.n; j++)
      if (!valid(b.orders[j]))
        return false;
    for (int j = 0; j < b.h; j++)
      if (!valid(b.history[j].order) || b.history[j].reason < 0 ||
          b.history[j].reason >= 10)
        return false;
  }
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 9; j++) {
      int n = data.counts[i][j];
      if (n < 1 || n > 512 || data.bars[i][j][n - 1].c != data.prices[i])
        return false;
      for (int k = 0; k < n; k++) {
        auto b = data.bars[i][j][k];
        if (b.l < 30000 || b.h > 200000 || min(b.o, b.c) < b.l ||
            max(b.o, b.c) > b.h)
          return false;
      }
    }
  return true;
}
inline bool save(const string &base, const Engine &e, Settings prefs) {
  data.magic = 0x56543403;
  data.seq = seq + 1;
  data.prefs = prefs;
  memcpy(data.marks, e.marks, sizeof data.marks);
  data.account = e.account;
  data.t = e.t;
  data.nextId = e.nextId;
  for (int i = 0; i < 3; i++) {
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
  for (int i = 0; i < 3; i++) {
    auto &m = e.market[i];
    m.seed = data.seeds[i];
    m.bid = data.prices[i];
    for (int j = 0; j < 9; j++) {
      auto first = data.bars[i][j];
      m.candles[j].assign(first, first + data.counts[i][j]);
    }
  }
  for (int i = 0; i < 2; i++) {
    auto &book = e.books[i];
    auto &d = data.books[i];
    book.balance = d.balance;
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
    fprintf(f, "%d,%s,%s,%.2f,%.5f,%.5f,%.2f,%s,%d\n", o.id, names[o.symbol],
            types[o.type], o.size / 100., o.entry / 1e5, h.price / 1e5,
            h.cents / 100., h.reason, o.closed);
  }
  bool ok = !ferror(f);
  return fclose(f) == 0 && ok;
}
} // namespace storage
