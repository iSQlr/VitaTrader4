#include "engine.hpp"
#include <cassert>
int main() {
  for (int k = 0; k < 6; k++) {
    Engine e;
    Order o;
    o.type = k;
    o.size = 5;
    assert(e.place(o));
    auto &b = e.book();
    auto &m = e.market[0];
    auto a = b.orders.front();
    assert(a.pending() == (k >= 2));
    if (a.pending()) {
      e.settle();
      assert(b.orders.front().pending());
      m.bid = a.entry - (o.buy() ? m.spread : 0);
      e.settle();
    }
    assert(!b.orders.front().pending());
    assert(e.equity(b) == 999950);
    assert(!e.edit(0, 10, 10));
    assert(e.edit(0, 60, 80));
    m.bid += o.sign() * 30;
    e.close(b, 0, 2, "Partial");
    assert(b.balance == 1000040);
    m.bid += o.sign() * 60;
    e.settle();
    assert(b.balance == 1000280 && b.orders.empty());
    assert(e.place(o));
    if (k >= 2)
      e.close(b, 0, 5, "Cancel");
    else {
      m.bid -= o.sign() * 90;
      e.settle();
      assert(b.balance == 999780);
    }
    assert(b.orders.empty());
    assert(e.books[1].balance == 1000000);
  }
  Engine e;
  Order o;
  o.size = 0;
  assert(!e.place(o));
  o.size = 100;
  e.book().balance = 1;
  assert(!e.place(o));
  e.account = 1;
  for (int i = 0; i < 345600; i++) {
    if (i % 193 == 0) {
      o.type = i % 6;
      o.size = 1;
      e.place(o);
    }
    e.advance();
  }
  for (auto &m : e.market)
    for (auto &v : m.candles) {
      assert(v.size() <= 512 && v.back().c == m.bid);
      for (auto &bar : v)
        assert(bar.h >= max(bar.c, bar.o) && bar.l <= min(bar.c, bar.o));
    }
  assert(e.book().history.size() == 100);
}
