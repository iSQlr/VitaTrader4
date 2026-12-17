#include "analysis.hpp"
#include "storage.hpp"
#include <cassert>
int main() {
  Engine e;
  for (int i = 0; i < 500; i++)
    e.advance();
  auto &b = e.book();
  Order o;
  o.type = 2;
  o.expiry = 1;
  assert(e.place(o));
  e.advance();
  assert(b.orders.empty() && !strcmp(b.history.back().reason, "Expired"));
  o.type = 0;
  o.expiry = 0;
  o.trail = 50;
  assert(e.place(o));
  auto &m = e.market[0];
  m.bid += 70;
  e.settle();
  m.bid -= 50;
  e.settle();
  assert(b.orders.empty() && !strcmp(b.history.back().reason, "Trail"));
  e.advance();
  assert(e.place(o));
  e.marks[0][0][3] = {1, 20, 20, 105000, 105000};
  storage::Settings prefs{1, 2, 48, 1, 6, 1};
  assert(storage::save("testslot", e, prefs));
  e.advance();
  assert(storage::save("testslot", e, prefs));
  Engine restored;
  assert(storage::load("testslot", restored, prefs));
  assert(restored.t == e.t && restored.book().orders.size() == 1 &&
         restored.marks[0][0][3].p == 105000 && prefs.contrast == 1);
  e.advance();
  restored.advance();
  assert(restored.market[0].bid == e.market[0].bid);
  fclose(fopen("testslot.b", "wb"));
  assert(storage::load("testslot", restored, prefs) && restored.t == e.t - 2);
  restored.closeAll();
  assert(restored.book().orders.empty());
  assert(storage::report("result.csv", restored.book()));
  Summary stats(restored.book(), restored.t);
  assert(stats.trades == 2);
  b.balance = 0;
  e.stopOut();
  assert(b.orders.empty());
  vector<Bar> v;
  for (int i = 0; i < 60; i++)
    v.push_back({i, i + 1, i, i + 1});
  assert(study(v, 3).back() == 100 && study(v, 4).back() > 0 &&
         study(v, 5).back() == 1 && study(v, 6).back() == 100);
  remove("testslot.a");
  remove("testslot.b");
  remove("result.csv");
}
