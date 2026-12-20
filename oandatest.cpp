// Host tests for the JSON reader, the OANDA v20 client and the broker
// session, against a scripted fake server. No network.
#include "VitaMT4Engine/broker.hpp"
#include "VitaMT4Engine/json.hpp"
#include "VitaMT4Engine/oanda.hpp"
#include <cassert>
#include <unistd.h>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>
using namespace vt;
using namespace vt::oanda;

struct Fake : Transport {
  std::function<Response(const Request &)> reply;
  std::vector<Request> log;
  Response send(const Request &r) override {
    log.push_back(r);
    return reply(r);
  }
  int count(const std::string &needle) const {
    int n = 0;
    for (auto &r : log)
      n += (r.method + " " + r.path).find(needle) != std::string::npos;
    return n;
  }
};
Response ok(std::string body, long status = 200) { return {status, std::move(body), ""}; }
Response down() { return {0, "", "Couldn't connect to server"}; }

const char *accounts = R"({"accounts":[{"id":"101-004-1234567-001","tags":[]},{"id":"101-004-1234567-002","tags":[]}]})";
const char *summaryBody = R"({"account":{"id":"101-004-1234567-001","alias":"Primary","currency":"USD",
  "balance":"100000.0000","NAV":"100012.3456","unrealizedPL":"12.3456","marginUsed":"333.335",
  "marginAvailable":"99679.01","openTradeCount":1,"pendingOrderCount":0,"hedgingEnabled":false},
  "lastTransactionID":"6356"})";
const char *pricingBody = R"({"time":"1700000001.000000000","prices":[
  {"type":"PRICE","instrument":"EUR_USD","time":"1700000000.123456789","tradeable":true,
   "bids":[{"price":"1.10521","liquidity":10000000}],"asks":[{"price":"1.10535","liquidity":10000000}],
   "closeoutBid":"1.10521","closeoutAsk":"1.10535"},
  {"type":"PRICE","instrument":"USD_CHF","time":"1700000000.5","status":"non-tradeable",
   "bids":[],"asks":[],"closeoutBid":"0.88501","closeoutAsk":"0.88519"},
  {"type":"PRICE","instrument":"XAG_USD","time":"1700000000.5","tradeable":true,
   "bids":[{"price":"30.101"}],"asks":[{"price":"30.125"}]}]})";
const char *candleBody = R"({"instrument":"EUR_USD","granularity":"M5","candles":[
  {"complete":true,"volume":12,"time":"1700000000.000000000","mid":{"o":"1.10500","h":"1.10560","l":"1.10490","c":"1.10550"}},
  {"complete":false,"volume":3,"time":"1700000300.000000000","mid":{"o":"1.10550","h":"1.10570","l":"1.10540","c":"1.10565"}}]})";
const char *tradesBody = R"({"trades":[{"id":"6397","instrument":"EUR_USD","price":"1.10528","openTime":"1700000000.0",
  "initialUnits":"-2000","currentUnits":"-1000","state":"OPEN","realizedPL":"1.50","unrealizedPL":"-0.42",
  "stopLossOrder":{"price":"1.10900"},"takeProfitOrder":{"price":"1.10100"}},
  {"id":"../x","instrument":"EUR_USD","price":"1.1"}],"lastTransactionID":"6399"})";
const char *pendingBody = R"({"orders":[{"id":"6400","type":"LIMIT","instrument":"GBP_USD","units":"5000","price":"1.25000",
  "stopLossOnFill":{"price":"1.24500"}},{"id":"6401","type":"STOP_LOSS","tradeID":"6397","price":"1.10900"}],"lastTransactionID":"6401"})";

void testJson() {
  auto v = json::parse(R"( {"a":[1,-2.5e3,"x\u00e9\ud83d\ude00\n"],"b":{"c":true,"d":null}} )");
  assert(v && (*v)["a"].size() == 3 && (*v)["a"][1].str() == "-2.5e3");
  assert((*v)["a"][2].str() == "x\xc3\xa9\xf0\x9f\x98\x80\n");
  assert((*v)["b"]["c"].boolean && (*v)["b"]["d"].isNull() && (*v)["zz"]["y"].isNull());
  for (const char *bad : {"", "{", "[1,]", "{\"a\":}", "01", "1.", "\"\\x\"", "\"\x01\"",
                          "\"\\ud800\"", "\"\\udc00\"", "[1] 2", "tru", "{\"a\" 1}", "-"})
    assert(!json::parse(bad));
  std::string deep(40, '[');
  deep += std::string(40, ']');
  assert(!json::parse(deep) && json::parse(deep, 64));
  assert(json::quote("a\"b\\c\n\x01") == "\"a\\\"b\\\\c\\n\\u0001\"");
  assert(*json::fixed("1.10523", 5) == 110523 && *json::fixed("-0.5", 2) == -50);
  assert(*json::fixed("1.105235", 5) == 110524 && *json::fixed("-1.105235", 5) == -110524);
  assert(*json::fixed("100000.0000", 2) == 10000000 && *json::fixed("7", 3) == 7000);
  assert(*json::fixed(".5", 1) == 5 && !json::fixed("1e5", 0) && !json::fixed("1.2.3", 2));
  assert(!json::fixed("", 2) && !json::fixed("-", 2) && !json::fixed("99999999999999999999", 0));
  assert(json::decimal(110523, 5) == "1.10523" && json::decimal(-5, 2) == "-0.05");
  assert(json::decimal(7, 0) == "7");
}

void testRequests() {
  const std::string a = "101-004-1234567-001";
  assert(instrumentOf(0) == "EUR_USD" && instrumentOf(5) == "EUR_GBP" && instrumentOf(12).empty());
  assert(instrumentOf(6) == "USD_JPY" && instrumentOf(10) == "XAU_USD" && instrumentOf(11) == "NAS100_USD");
  assert(symbolOf("USD_CAD") == 3 && symbolOf("XAU_USD") == 10 && symbolOf("XAG_USD") == -1);
  assert(digitsOf(0) == 5 && digitsOf(6) == 3 && digitsOf(10) == 2 && digitsOf(11) == 2);
  // Prices go out with each instrument's own decimals; the Nasdaq at OANDA's 1.
  NewOrder g;
  g.type = NewOrder::Limit, g.symbol = 10, g.units = 1, g.price = 265012, g.sl = 264000;
  auto gb = json::parse(createOrder(a, g).body).value()["order"];
  assert(gb["price"].str() == "2650.12" && gb["stopLossOnFill"]["price"].str() == "2640.00");
  g.symbol = 11, g.price = 2100046, g.sl = 2099954;
  gb = json::parse(createOrder(a, g).body).value()["order"];
  assert(gb["price"].str() == "21000.5" && gb["stopLossOnFill"]["price"].str() == "20999.5");
  g.symbol = 6, g.price = 150512, g.sl = 0;
  assert(json::parse(createOrder(a, g).body).value()["order"]["price"].str() == "150.512");
  assert(json::parse(setTradeLevels(a, "1", 264000, 0, 10).body).value()["stopLoss"]["price"].str() ==
         "2640.00");
  auto p = pricing(a, {0, 1, 12});
  assert(p.path == "/v3/accounts/" + a + "/pricing?instruments=EUR_USD%2CGBP_USD");
  auto c = candles(a, 1, 8, 99999);
  assert(c.path.find("/instruments/GBP_USD/candles?price=M&granularity=M&count=5000") !=
         std::string::npos);
  assert(candles(a, 0, 1, 10).path.find("granularity=M5") != std::string::npos);
  NewOrder m;
  m.symbol = 0, m.units = -1500, m.sl = 110900, m.tp = 110100, m.trail = 250;
  m.clientId = "vt4-1-1";
  auto r = createOrder(a, m);
  assert(r.method == "POST" && r.path == "/v3/accounts/" + a + "/orders");
  auto body = json::parse(r.body);
  assert(body);
  const auto &o = (*body)["order"];
  assert(o["type"].str() == "MARKET" && o["units"].str() == "-1500" &&
         o["timeInForce"].str() == "FOK" && !o.has("price"));
  assert(o["stopLossOnFill"]["price"].str() == "1.10900" &&
         o["takeProfitOnFill"]["price"].str() == "1.10100" &&
         o["trailingStopLossOnFill"]["distance"].str() == "0.00250");
  assert(o["clientExtensions"]["id"].str() == "vt4-1-1");
  NewOrder l;
  l.type = NewOrder::Limit, l.symbol = 1, l.units = 1000, l.price = 125000,
  l.expiry = 1700000000;
  auto lb = json::parse(createOrder(a, l).body);
  assert(lb && (*lb)["order"]["type"].str() == "LIMIT" &&
         (*lb)["order"]["price"].str() == "1.25000" &&
         (*lb)["order"]["timeInForce"].str() == "GTD" &&
         (*lb)["order"]["gtdTime"].str() == "2023-11-14T22:13:20Z" &&
         !(*lb)["order"].has("stopLossOnFill"));
  l.expiry = 0;
  assert(json::parse(createOrder(a, l).body).value()["order"]["timeInForce"].str() == "GTC");
  auto close = closeTrade(a, "6397", 0);
  assert(close.method == "PUT" && close.body == "{\"units\":\"ALL\"}" &&
         close.path == "/v3/accounts/" + a + "/trades/6397/close");
  assert(closeTrade(a, "6397", 500).body == "{\"units\":\"500\"}");
  auto lv = json::parse(setTradeLevels(a, "6397", 110900, 0).body);
  assert(lv && (*lv)["stopLoss"]["price"].str() == "1.10900" &&
         (*lv).has("takeProfit") && (*lv)["takeProfit"].isNull());
  assert(lookup(a, "vt4-1-1").path == "/v3/accounts/" + a + "/orders/@vt4-1-1");
}

void testParsers() {
  auto ids = parseAccounts(accounts);
  assert(ids && ids->size() == 2 && (*ids)[1] == "101-004-1234567-002");
  auto s = parseSummary(summaryBody);
  assert(s && s->balance == 10000000 && s->nav == 10001235 && s->unrealized == 1235 &&
         s->marginUsed == 33334 && s->openTrades == 1 && s->currency == "USD" &&
         s->lastTransactionID == "6356");
  assert(!parseSummary("{\"account\":{\"id\":\"x/y\",\"balance\":\"1\"}}"));
  auto q = parsePricing(pricingBody);
  assert(q && q->size() == 2);
  assert((*q)[0].symbol == 0 && (*q)[0].bid == 110521 && (*q)[0].ask == 110535 &&
         (*q)[0].tradeable && (*q)[0].time == 1700000000);
  assert((*q)[1].symbol == 4 && (*q)[1].bid == 88501 && !(*q)[1].tradeable);
  auto jpy = parsePricing(R"({"prices":[{"instrument":"USD_JPY","tradeable":true,"time":"1.0",
    "bids":[{"price":"150.512"}],"asks":[{"price":"150.524"}]},{"instrument":"NAS100_USD","tradeable":true,
    "time":"1.0","bids":[{"price":"21000.4"}],"asks":[{"price":"21001.6"}]}]})");
  assert(jpy && jpy->size() == 2 && (*jpy)[0].bid == 150512 && (*jpy)[1].bid == 2100040 &&
         (*jpy)[1].ask == 2100160);
  auto k = parseCandles(candleBody);
  assert(k && k->size() == 2 && (*k)[0].h == 110560 && (*k)[0].complete && !(*k)[1].complete);
  // High below low, or time going backwards, is refused outright.
  assert(!parseCandles(R"({"candles":[{"time":"1","mid":{"o":"1","h":"0.9","l":"1","c":"1"}}]})"));
  assert(!parseCandles(R"({"candles":[{"time":"2","mid":{"o":"1","h":"1","l":"1","c":"1"}},
                                       {"time":"1","mid":{"o":"1","h":"1","l":"1","c":"1"}}]})"));
  auto t = parseTrades(tradesBody);
  assert(t && t->size() == 1); // the unsafe ID is dropped
  assert((*t)[0].units == -1000 && (*t)[0].price == 110528 && (*t)[0].sl == 110900 &&
         (*t)[0].tp == 110100 && (*t)[0].unrealized == -42 && (*t)[0].realized == 150);
  auto p = parsePending(pendingBody);
  assert(p && p->size() == 1 && (*p)[0].symbol == 1 && (*p)[0].price == 125000 &&
         (*p)[0].sl == 124500);
  assert(!parseTrades("{}") && !parsePending("[]") && !parsePricing("nope"));
}

void testOrders() {
  const std::string a = "101-004-1234567-001";
  NewOrder o;
  o.symbol = 0, o.units = 1000;
  Fake f;
  // Filled.
  f.reply = [](const Request &) {
    return ok(R"({"orderCreateTransaction":{"id":"7"},"orderFillTransaction":{"id":"8","price":"1.10535",
      "tradeOpened":{"tradeID":"8","units":"1000"}},"lastTransactionID":"8"})", 201);
  };
  auto r = placeOrder(f, a, o, 100);
  assert(r.outcome == Outcome::Filled && r.tradeId == "8" && r.price == 110535 && f.log.size() == 1);
  assert(json::parse(f.log[0].body).value()["order"]["clientExtensions"]["id"].str().rfind("vt4-100-", 0) == 0);
  // Rejected with OANDA's reason; no lookup, no resend.
  f.log.clear();
  f.reply = [](const Request &) {
    return ok(R"({"orderRejectTransaction":{"rejectReason":"INSUFFICIENT_MARGIN"},
      "errorCode":"INSUFFICIENT_MARGIN","errorMessage":"Insufficient margin"})", 400);
  };
  r = placeOrder(f, a, o, 100);
  assert(r.outcome == Outcome::Rejected && f.log.size() == 1 &&
         r.message.find("Insufficient margin") != std::string::npos &&
         r.message.find("INSUFFICIENT_MARGIN") != std::string::npos);
  // FOK cancelled.
  f.log.clear();
  f.reply = [](const Request &) {
    return ok(R"({"orderCreateTransaction":{"id":"9"},"orderCancelTransaction":{"reason":"MARKET_HALTED"}})", 201);
  };
  r = placeOrder(f, a, o, 100);
  assert(r.outcome == Outcome::Cancelled && r.message == "MARKET_HALTED");
  // Lost reply: one lookup by client ID; it was filled.
  for (int variant = 0; variant < 4; variant++) {
    Fake g;
    g.reply = [&](const Request &q) -> Response {
      if (q.method == "POST")
        return variant == 3 ? ok("<html>bad gateway</html>", 502) : down();
      if (variant == 0)
        return ok(R"({"order":{"id":"10","state":"FILLED","tradeOpenedID":"11"}})");
      if (variant == 1)
        return ok(R"({"errorMessage":"Order not found"})", 404);
      return down();
    };
    o.clientId = "vt4-5-5";
    r = placeOrder(g, a, o, 100);
    assert(g.log.size() == 2 && g.log[1].path == "/v3/accounts/" + a + "/orders/@vt4-5-5");
    assert(g.count("POST") == 1); // never resent
    if (variant == 0)
      assert(r.outcome == Outcome::Filled && r.tradeId == "11");
    else if (variant == 1)
      assert(r.outcome == Outcome::NotFound);
    else
      assert(r.outcome == Outcome::Unknown &&
             r.message.find("vt4-5-5") != std::string::npos);
  }
  o.clientId.clear();
  // Refused locally before anything is sent.
  Fake none;
  none.reply = [](const Request &) { return down(); };
  NewOrder bad = o;
  bad.units = 0;
  assert(placeOrder(none, a, bad, 1).outcome == Outcome::Rejected);
  bad = o;
  bad.type = NewOrder::Stop;
  assert(placeOrder(none, a, bad, 1).outcome == Outcome::Rejected);
  bad = o;
  bad.clientId = "a b";
  assert(placeOrder(none, a, bad, 1).outcome == Outcome::Rejected);
  assert(placeOrder(none, "../../x", o, 1).outcome == Outcome::Rejected);
  assert(none.log.empty());
  assert(!closeTradeUnits(none, a, "1/../2", 0) && none.log.empty());
  assert(describe(ok("", 401)).find("token") != std::string::npos);
}

void testLogin() {
  Fake f;
  f.reply = [](const Request &q) -> Response {
    if (q.path == "/v3/accounts")
      return ok(accounts);
    if (q.path.find("/summary") != std::string::npos)
      return ok(summaryBody);
    return ok("{}", 404);
  };
  auto r = login(f, "");
  assert(r && r.value->id == "101-004-1234567-001");
  r = login(f, "101-004-1234567-009");
  assert(!r && r.refused && f.count("summary") == 1);
  f.reply = [](const Request &) { return ok(R"({"errorMessage":"Insufficient authorization"})", 401); };
  r = login(f, "");
  assert(!r && r.refused && r.error.find("401") != std::string::npos);
  f.reply = [](const Request &) { return down(); };
  r = login(f, "");
  assert(!r && r.network && !r.refused);
}

// Drives the broker on a fake clock, without a thread.
struct Rig {
  std::uint64_t now = 1000;
  bool link = true;
  int made = 0;
  Fake *last = nullptr;
  std::function<Response(const Request &)> server;
  std::unique_ptr<OandaBroker> b;
  static std::uint32_t mid() { return 0x80000000u; }
  Rig() {
    b.reset(new OandaBroker(
        [this](Env, const Secret &token) -> std::unique_ptr<Transport> {
          assert(token.reveal() == "0123456789abcdef-0123456789abcdef");
          made++;
          auto f = std::make_unique<Fake>();
          f->reply = [this](const Request &q) { return server(q); };
          last = f.get();
          return f;
        },
        [this] { return now; }, [this] { return link; }, mid));
  }
  void run(int steps, std::uint64_t dt = 100) {
    for (int i = 0; i < steps; i++) {
      b->step();
      now += dt;
    }
  }
};
Response healthy(const Request &q) {
  if (q.path == "/v3/accounts")
    return ok(accounts);
  if (q.path.find("/summary") != std::string::npos)
    return ok(summaryBody);
  if (q.path.find("/pricing") != std::string::npos)
    return ok(pricingBody);
  if (q.path.find("/candles") != std::string::npos)
    return ok(candleBody);
  if (q.path.find("/openTrades") != std::string::npos)
    return ok(tradesBody);
  if (q.path.find("/pendingOrders") != std::string::npos)
    return ok(pendingBody);
  if (q.path.find("state=CLOSED") != std::string::npos)
    return ok(R"({"trades":[{"id":"6390","instrument":"GBP_USD","price":"1.25","state":"CLOSED",
      "initialUnits":"1000","currentUnits":"0","realizedPL":"-3.10","closeTime":"1700000100.0","averageClosePrice":"1.24690"}]})");
  return ok("{}", 404);
}

void testBroker() {
  const Secret token("0123456789abcdef-0123456789abcdef");
  Rig g;
  g.server = healthy;
  g.b->watch(0, 1);
  g.b->signIn(Env::Practice, token, "");
  assert(g.b->view().state == Broker::State::Connecting);
  g.run(1);
  auto v = g.b->view();
  assert(v.state == Broker::State::Online && v.account.id == "101-004-1234567-001");
  g.run(6);
  v = g.b->view();
  assert(v.quotes[0].bid == 110521 && v.trades.size() == 1 && v.pending.size() == 1 &&
         v.candles.size() == 2 && v.candleSymbol == 0 && v.candleFrame == 1 &&
         v.closed.size() == 1 && v.closed[0].realized == -310);
  // Prices poll about once a second, not every step.
  int before = g.last->count("/pricing");
  g.run(30);
  int polls = g.last->count("/pricing") - before;
  assert(polls >= 2 && polls <= 4);
  // Changing the chart fetches its candles straight away.
  g.b->watch(1, 4);
  g.run(2);
  assert(g.last->log.back().path.find("GBP_USD/candles") != std::string::npos ||
         g.b->view().candleSymbol == 1);
  // An order goes out once and its result is reported.
  int posts = 0;
  g.server = [&](const Request &q) -> Response {
    if (q.method == "POST") {
      posts++;
      return ok(R"({"orderCreateTransaction":{"id":"20"},"orderFillTransaction":{"id":"21","price":"1.10535",
        "tradeOpened":{"tradeID":"21"}}})", 201);
    }
    return healthy(q);
  };
  Broker::Command c;
  c.kind = Broker::Command::Order;
  c.order.symbol = 0, c.order.units = 1000;
  std::string why;
  assert(g.b->submit(c, why));
  assert(!g.b->submit(c, why) && why.find("Still working") != std::string::npos);
  auto seq = g.b->view().resultSeq;
  g.run(10);
  v = g.b->view();
  assert(posts == 1 && !v.busy && v.resultOk && v.resultSeq == seq + 1 &&
         v.result.find("trade 21") != std::string::npos);
  // Lost connection: retries with backoff, then recovers; nothing resent.
  g.server = [](const Request &) { return down(); };
  g.run(40);
  v = g.b->view();
  assert(v.state == Broker::State::Retrying && posts == 1);
  int made = g.made;
  g.run(5);
  assert(g.made - made <= 1); // backoff: not one attempt per step
  g.server = healthy;
  g.run(200, 100); // up to 20 s
  assert(g.b->view().state == Broker::State::Online);
  // No Wi-Fi: waits without attempting.
  g.server = [](const Request &) { return down(); };
  g.run(20);
  g.link = false;
  made = g.made;
  g.run(400);
  assert(g.made == made && g.b->view().message == "Waiting for Wi-Fi");
  g.link = true;
  g.server = healthy;
  g.run(700);
  assert(g.b->view().state == Broker::State::Online);
  // Token revoked: stops for good.
  g.server = [](const Request &) { return ok(R"({"errorMessage":"Insufficient authorization"})", 401); };
  g.run(30);
  v = g.b->view();
  assert(v.state == Broker::State::Refused);
  made = g.made;
  g.server = healthy;
  g.run(1000);
  assert(g.made == made && g.b->view().state == Broker::State::Refused);
  // Signing out drops everything shown.
  g.b->signIn(Env::Practice, token, "");
  g.run(3);
  assert(g.b->view().state == Broker::State::Online);
  g.b->signOut();
  g.run(3);
  v = g.b->view();
  assert(v.state == Broker::State::Off && v.trades.empty() && v.quotes[0].bid == 0);
  assert(!g.b->submit(c, why) && why.find("Not signed in") != std::string::npos);
  // Live: read-only.
  g.b->signIn(Env::Live, token, "");
  g.run(3);
  v = g.b->view();
  assert(v.state == Broker::State::Online && v.live);
  posts = 0;
  assert(!g.b->submit(c, why) && why.find("Live trading is off") != std::string::npos);
  g.run(10);
  assert(posts == 0);
  // Account not on the token: refused, no retries.
  g.b->signIn(Env::Practice, token, "101-004-0000000-001");
  g.run(50);
  assert(g.b->view().state == Broker::State::Refused);
}

void testThread() {
  // The real thread: sign in, see prices, stop cleanly.
  Fake *shared = nullptr;
  std::mutex m;
  OandaBroker b(
      [&](Env, const Secret &) -> std::unique_ptr<Transport> {
        auto f = std::make_unique<Fake>();
        f->reply = healthy;
        std::lock_guard<std::mutex> g(m);
        shared = f.get();
        return f;
      },
      [] {
        static std::uint64_t t = 0;
        return t += 50;
      },
      [] { return true; }, [] { return 7u; });
  assert(b.start());
  b.signIn(Env::Practice, Secret("0123456789abcdef-0123456789abcdef"), "");
  for (int i = 0; i < 100 && b.view().quotes[0].bid == 0; i++)
    usleep(20000);
  assert(b.view().quotes[0].bid == 110521);
  b.stop();
  (void)shared;
}

int main() {
  testJson();
  testRequests();
  testParsers();
  testOrders();
  testLogin();
  testBroker();
  testThread();
  std::puts("oanda: PASS");
}
