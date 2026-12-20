#include "storage.hpp"
#include <cassert>
#include <cstring>
int main() {
  // USD conversion: quote-USD symbols unchanged, USD-base divides by the
  // rate, GBP crosses multiply by GBPUSD.
  Engine e;
  e.market[3].bid = 125000; // USDCAD 1.25
  e.market[GBPUSD].bid = 130000;
  e.market[EURUSD].bid = 110000;
  assert(e.toUsd(0, 12345) == 12345);
  assert(e.toUsd(3, 12500) == 10000); // CAD 125.00 = USD 100.00
  assert(e.toUsd(5, 10000) == 13000); // GBP 100.00 = USD 130.00
  Order o;
  o.size = 100; // one lot
  o.symbol = 3;
  assert(e.margin(o) == 100000); // USD 100,000 / 100 = USD 1,000.00
  o.symbol = 5;
  assert(e.margin(o) == 110000); // EUR 100,000 at 1.10 / 100
  o.symbol = 0;
  assert(e.margin(o) == 110000);
  // Profit on USDCAD: 100 points on one lot = CAD 100 -> USD 80 at 1.25.
  o.symbol = 3;
  o.type = 0;
  o.sl = 0;
  o.tp = 0;
  assert(e.place(o));
  auto &b = e.book();
  e.market[3].bid += 100;
  assert(b.orders[0].entry == 125018); // ask = bid + 18 point spread
  assert(e.profit(b.orders[0]) == 82LL * 100 * 100000 / 125100);
  // Bulk close scopes.
  e.closeAll();
  Order buy;
  buy.sl = buy.tp = 0;
  buy.symbol = 0;
  assert(e.place(buy)); // will win
  buy.symbol = 1;
  buy.type = 1; // sell GBPUSD, will lose
  assert(e.place(buy));
  buy.type = 2; // pending, never a winner or loser
  buy.symbol = 2;
  assert(e.place(buy));
  e.market[0].bid += 500;
  e.market[1].bid += 500;
  assert(e.closeWhere(Engine::Winners) == 1 && b.orders.size() == 2);
  assert(e.closeWhere(Engine::Losers) == 1 && b.orders.size() == 1);
  assert(e.closeWhere(Engine::Symbol, 0) == 0);
  assert(e.closeWhere(Engine::Symbol, 2) == 1 && b.orders.empty());
  // Reverse: closes a buy and opens a sell with the same size and levels.
  Order r;
  r.size = 3;
  r.sl = 100;
  r.tp = 250;
  assert(e.place(r));
  size_t fills = b.history.size();
  assert(e.reverse(0) == 0);
  assert(b.orders.size() == 1 && !b.orders[0].buy() && b.orders[0].size == 3 &&
         b.orders[0].sl == 100 && b.orders[0].tp == 250 &&
         b.history.size() == fills + 1);
  r.type = 2;
  assert(e.place(r) && e.reverse(1) == 1); // pending cannot be reversed
  // Reverse that cannot get margin: closes, then reports the rejection.
  e.closeAll();
  r.type = 0;
  r.size = 100;
  r.sl = 0;
  r.tp = 0;
  assert(e.place(r));
  b.balance = 1; // after the loss, nothing is left for a new position
  e.market[0].bid -= 1000;
  assert(e.reverse(0) == 2 && b.orders.empty());
  // Migration: a 0.4 save (three symbols, one drawing per chart) loads.
  Engine v;
  for (int i = 0; i < 300; i++)
    v.advance();
  Order keep;
  assert(v.place(keep));
  auto &old = storage::old;
  memset(&old, 0, sizeof old);
  old.magic = storage::magicV3;
  old.seq = 5;
  old.prefs = {2, 3, 48, 1, 4};
  old.marks[1][3] = {6, 0, 0, 120000, 120000};
  old.t = v.t;
  old.nextId = v.nextId;
  for (int i = 0; i < 3; i++) {
    old.seeds[i] = v.market[i].seed;
    old.prices[i] = v.market[i].bid;
    for (int j = 0; j < 9; j++) {
      auto &c = v.market[i].candles[j];
      old.counts[i][j] = int(c.size());
      std::copy(c.begin(), c.end(), old.bars[i][j]);
    }
  }
  old.books[0].balance = v.books[0].balance;
  old.books[0].n = 1;
  old.books[0].orders[0] = v.books[0].orders[0];
  old.books[1].balance = 1000000;
  unsigned crc = storage::checksum(old);
  FILE *f = fopen("migrate.a", "wb");
  fwrite(&old, sizeof old, 1, f);
  fwrite(&crc, sizeof crc, 1, f);
  fclose(f);
  remove("migrate.b");
  Engine loaded;
  storage::Settings p{};
  assert(storage::load("migrate", loaded, p));
  assert(p.sym == 2 && p.frame == 3 && p.indicator == 4 && p.contrast == 0);
  assert(loaded.t == v.t && loaded.books[0].orders.size() == 1);
  assert(loaded.marks[1][3][0].tool == 6 && !loaded.marks[1][3][1].tool);
  assert(loaded.market[0].bid == v.market[0].bid);
  assert(loaded.market[4].candles[0].size() == 1 && loaded.market[4].bid > 0);
  // It saves back in the new format and loads again, new symbols included.
  loaded.advance();
  assert(storage::save("migrate", loaded, p));
  Engine again;
  assert(storage::load("migrate", again, p) && again.t == loaded.t &&
         again.market[5].bid == loaded.market[5].bid);
  // A truncated or tampered file is rejected.
  f = fopen("migrate.a", "r+b");
  fseek(f, 100, SEEK_SET);
  fputc(0x5a, f);
  fclose(f);
  remove("migrate.b");
  assert(!storage::load("migrate", again, p));
  remove("migrate.a");

  // New instruments: P/L and margin in their own units.
  Engine x;
  x.market[GBPUSD].bid = 130000;
  x.market[USDJPY].bid = 150000; // USDJPY 150.000
  x.market[10].bid = 265000;     // gold 2650.00
  x.market[11].bid = 2100000;    // Nasdaq 21000.00
  // Gold: 1 lot = 100 oz, so $1.00 on one lot is $100.00; 0.01 lot pays $1.00.
  assert(Engine::quoteCents(10, 100, 1) == 100);
  assert(Engine::quoteCents(10, 100, 100) == 10000);
  // Nasdaq: 1 lot = $1 per index point; 0.01 lot over 100 index points = $1.00.
  assert(Engine::quoteCents(11, 10000, 1) == 100);
  // USDJPY: 100 points (0.100 yen) on one lot = 10,000 yen = $66.66 at 150.
  assert(Engine::quoteCents(6, 100, 100) == 1000000);
  assert(x.toUsd(6, 1000000) == 6666);
  // EURJPY converts yen through USDJPY too.
  assert(x.toUsd(8, 1500000) == 10000);
  Order g;
  g.size = 1, g.symbol = 10; // 0.01 lot of gold: 1 oz, $2,650 notional
  assert(x.margin(g, 100) == 2650 && x.margin(g, 500) == 530);
  g.symbol = 11; // 0.01 Nasdaq contract: $210 notional
  assert(x.margin(g, 100) == 210);
  g.symbol = 9; // GBPJPY, base priced through GBPUSD: 1,000 GBP at 1.30
  assert(x.margin(g, 100) == 1300);
  // A $5 account at 1:500 can open 0.01 lot of EURUSD (about $2.16 margin).
  x.reset(0, 500, 500);
  assert(x.books[0].balance == 500 && x.books[0].deposit == 500 && x.books[0].leverage == 500);
  x.account = 0;
  Order tiny;
  tiny.size = 1, tiny.sl = 0, tiny.tp = 0;
  assert(x.place(tiny));
  x.closeAll();
  assert(x.books[0].realized == x.books[0].balance - 500);
  x.reset(1, 1, 100); // below the minimum becomes $5
  assert(x.books[1].balance == 500);
  // Gold moves in its own steps in the simulator and stays positive.
  for (int i = 0; i < 2000; i++)
    x.advance();
  assert(x.market[10].bid >= 265000 / 2 && x.market[11].bid > 1000000);

  // Migration: a 0.5-0.8 save (six symbols) loads; new symbols start fresh.
  Engine w;
  for (int i = 0; i < 300; i++)
    w.advance();
  Order held;
  assert(w.place(held));
  w.close(w.book(), 0, 1, "Manual");
  auto &v4 = storage::v4;
  memset(&v4, 0, sizeof v4);
  v4.magic = storage::magicV4;
  v4.seq = 9;
  v4.prefs = {1, 2, 48, 0, 3, 1};
  v4.t = w.t;
  v4.nextId = w.nextId;
  for (int i = 0; i < 6; i++) {
    v4.seeds[i] = w.market[i].seed;
    v4.prices[i] = w.market[i].bid;
    for (int j = 0; j < 9; j++) {
      auto &c = w.market[i].candles[j];
      v4.counts[i][j] = int(c.size());
      std::copy(c.begin(), c.end(), v4.bars[i][j]);
    }
  }
  v4.books[0].balance = w.books[0].balance;
  v4.books[0].h = 1;
  v4.books[0].history[0] = {w.books[0].history[0].order, w.books[0].history[0].price,
                            w.books[0].history[0].cents, 2};
  v4.books[1].balance = 1000000;
  crc = storage::checksum(v4);
  f = fopen("migrate4.a", "wb");
  fwrite(&v4, sizeof v4, 1, f);
  fwrite(&crc, sizeof crc, 1, f);
  fclose(f);
  remove("migrate4.b");
  Engine fresh4;
  storage::Settings p4{};
  assert(storage::load("migrate4", fresh4, p4));
  assert(p4.sym == 1 && p4.contrast == 1 && p4.watch == storage::Settings::allSymbols);
  assert(fresh4.market[5].bid == w.market[5].bid && fresh4.market[10].bid == specs[10].start);
  assert(fresh4.books[0].history.size() == 1 && fresh4.books[0].leverage == 100 &&
         fresh4.books[0].deposit == 1000000 &&
         fresh4.books[0].realized == w.books[0].history[0].cents);
  p4.watch = 0b100000000101; // EURUSD, AUDUSD, Nasdaq
  assert(storage::save("migrate4", fresh4, p4));
  storage::Settings back{};
  Engine again4;
  assert(storage::load("migrate4", again4, back) && back.watch == 0b100000000101);
  remove("migrate4.a");
  remove("migrate4.b");
}
