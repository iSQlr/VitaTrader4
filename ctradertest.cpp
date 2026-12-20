// cTrader Open API session against a scripted fake server speaking the JSON
// protocol (payload numbers and fields from Spotware's proto definitions).
#include "VitaMT4Engine/ctbroker.hpp"
#include "VitaMT4Engine/ctrader.hpp"
#include <cassert>
#include <cstdio>
#include <deque>
#include <string>
#include <vector>
using namespace vt;
using vt::json::Value;

struct Server {
  std::deque<std::string> out;
  std::vector<std::string> seen; // every request
  bool alive = true, silent = false, rejectOrders = false;
  std::string clientId = "good-id";
  int heartbeats = 0, nextPosition = 900, nextOrder = 500;
  struct Pos {
    long long id, symbolId, volume;
    int side;
    std::string label, price;
  };
  std::vector<Pos> positions;
  struct Ord {
    long long id, symbolId, volume;
    int side, type;
    std::string clientOrderId, price;
  };
  std::vector<Ord> orders;
  void reply(int type, const std::string &id, const std::string &payload) {
    out.push_back(ctrader::request(type, id, payload));
  }
  std::string positionJson(const Pos &p) {
    return "{\"positionId\":" + std::to_string(p.id) + ",\"tradeData\":{\"symbolId\":" + std::to_string(p.symbolId) +
           ",\"volume\":" + std::to_string(p.volume) + ",\"tradeSide\":" + std::to_string(p.side) +
           ",\"openTimestamp\":1700000000000,\"label\":\"" + p.label + "\"},\"positionStatus\":1,\"swap\":0,"
           "\"price\":" + p.price + ",\"stopLoss\":1.10435,\"usedMargin\":216000000,\"moneyDigits\":8}";
  }
  void receive(const std::string &text) {
    seen.push_back(text);
    auto m = ctrader::parse(text);
    assert(m);
    const Value &p = m->payload;
    auto acct = [&] { return std::to_string(p["ctidTraderAccountId"].integer().value_or(0)); };
    switch (m->type) {
    case 51:
      heartbeats++;
      return;
    case 2100:
      if (p["clientId"].str() == clientId && p["clientSecret"].str() == "secret")
        return reply(2101, m->id, "{}");
      alive = false; // the real server closes after this
      return reply(2142, m->id, R"({"errorCode":"CH_CLIENT_AUTH_FAILURE","description":"clientId or clientSecret is incorrect"})");
    case 2149:
      assert(p["accessToken"].str() == "token-abc");
      return reply(2150, m->id, R"({"accessToken":"token-abc","ctidTraderAccount":[
        {"ctidTraderAccountId":111,"isLive":false,"traderLogin":5123456,"brokerTitleShort":"IC Markets"},
        {"ctidTraderAccountId":222,"isLive":true,"traderLogin":9999,"brokerTitleShort":"IC Markets"}]})");
    case 2102:
      return reply(2103, m->id, "{\"ctidTraderAccountId\":" + acct() + "}");
    case 2121:
      // $1,000.00 with moneyDigits 8.
      return reply(2122, m->id, "{\"ctidTraderAccountId\":" + acct() +
                                    R"(,"trader":{"ctidTraderAccountId":111,"balance":100000000000,"moneyDigits":8,"depositAssetId":15,"traderLogin":5123456}})");
    case 2112:
      return reply(2113, m->id, R"({"asset":[{"assetId":4,"name":"EUR"},{"assetId":15,"name":"USD","displayName":"USD"}]})");
    case 2114:
      return reply(2115, m->id, R"({"symbol":[{"symbolId":1,"symbolName":"EURUSD","enabled":true},
        {"symbolId":2,"symbolName":"GBPUSD","enabled":true},{"symbolId":41,"symbolName":"XAUUSD","enabled":true},
        {"symbolId":100,"symbolName":"USTEC","enabled":true},{"symbolId":7,"symbolName":"EURUSD.x","enabled":true}]})");
    case 2116:
      return reply(2117, m->id, R"({"symbol":[
        {"symbolId":1,"digits":5,"pipPosition":4,"lotSize":10000000,"minVolume":100000,"stepVolume":100000},
        {"symbolId":2,"digits":5,"pipPosition":4,"lotSize":10000000,"minVolume":100000,"stepVolume":100000},
        {"symbolId":41,"digits":2,"pipPosition":1,"lotSize":10000,"minVolume":100,"stepVolume":100},
        {"symbolId":100,"digits":2,"pipPosition":0,"lotSize":100,"minVolume":10,"stepVolume":10}]})");
    case 2127:
      reply(2128, m->id, "{}");
      reply(2131, "", R"({"ctidTraderAccountId":111,"symbolId":1,"bid":110521,"ask":110535})");
      reply(2131, "", R"({"ctidTraderAccountId":111,"symbolId":41,"bid":265012000,"ask":265042000})");
      reply(2131, "", R"({"ctidTraderAccountId":111,"symbolId":100,"bid":2100045000,"ask":2100160000})");
      return;
    case 2124: {
      std::string list, ords;
      for (auto &x : positions)
        list += (list.empty() ? "" : ",") + positionJson(x);
      for (auto &o : orders)
        ords += (ords.empty() ? "" : ",") + std::string("{\"orderId\":") + std::to_string(o.id) +
                ",\"tradeData\":{\"symbolId\":" + std::to_string(o.symbolId) + ",\"volume\":" +
                std::to_string(o.volume) + ",\"tradeSide\":" + std::to_string(o.side) + "},\"orderType\":" +
                std::to_string(o.type) + ",\"orderStatus\":1,\"limitPrice\":" + o.price + ",\"clientOrderId\":\"" +
                o.clientOrderId + "\"}";
      // A stop-loss order belongs to a position, not the pending list.
      ords += std::string(ords.empty() ? "" : ",") +
              R"({"orderId":77,"tradeData":{"symbolId":1,"volume":100000,"tradeSide":2},"orderType":4,"orderStatus":1,"closingOrder":true})";
      return reply(2125, m->id, "{\"ctidTraderAccountId\":111,\"position\":[" + list + "],\"order\":[" + ords + "]}");
    }
    case 2187: {
      std::string list;
      for (auto &x : positions)
        list += (list.empty() ? "" : ",") + std::string("{\"positionId\":") + std::to_string(x.id) +
                ",\"grossUnrealizedPnL\":125,\"netUnrealizedPnL\":-42}";
      return reply(2188, m->id, "{\"ctidTraderAccountId\":111,\"positionUnrealizedPnL\":[" + list + "],\"moneyDigits\":2}");
    }
    case 2137: {
      // Bars a minute apart starting at minute 28333333; low 1.10500.
      std::string list;
      for (int i = 0; i < 50; i++)
        list += (list.empty() ? "" : ",") + std::string("{\"volume\":10,\"low\":110500,\"deltaOpen\":10,\"deltaHigh\":60,\"deltaClose\":40,\"utcTimestampInMinutes\":") +
                std::to_string(28333333 + i) + "}";
      return reply(2138, m->id, "{\"ctidTraderAccountId\":111,\"period\":" + std::to_string(p["period"].integer().value_or(0)) +
                                    ",\"trendbar\":[" + list + "]}");
    }
    case 2133:
      return reply(2134, m->id, R"({"ctidTraderAccountId":111,"hasMore":false,"deal":[
        {"dealId":1,"orderId":2,"positionId":800,"volume":100000,"filledVolume":100000,"symbolId":1,"createTimestamp":1,
         "executionTimestamp":1700000000000,"executionPrice":1.10400,"tradeSide":1,"dealStatus":2},
        {"dealId":3,"orderId":4,"positionId":800,"volume":100000,"filledVolume":100000,"symbolId":1,"createTimestamp":2,
         "executionTimestamp":1700000600000,"executionPrice":1.10600,"tradeSide":2,"dealStatus":2,
         "closePositionDetail":{"entryPrice":1.104,"grossProfit":200,"swap":-5,"commission":-7,"balance":100188,"moneyDigits":2}}]})");
    case 2106: {
      if (rejectOrders)
        return reply(2132, "", R"({"ctidTraderAccountId":111,"errorCode":"NOT_ENOUGH_MONEY","description":"Not enough money"})");
      std::string cid = p["clientOrderId"].str();
      assert(p["label"].str() == cid);
      long long type = p["orderType"].integer().value_or(0);
      if (type != 1) {
        Ord o{nextOrder++, p["symbolId"].integer().value_or(0), p["volume"].integer().value_or(0),
              int(p["tradeSide"].integer().value_or(1)), int(type), cid, p["limitPrice"].str()};
        orders.push_back(o);
        return reply(2126, m->id, "{\"ctidTraderAccountId\":111,\"executionType\":2,\"order\":{\"orderId\":" +
                                      std::to_string(o.id) + ",\"orderType\":" + std::to_string(type) +
                                      ",\"clientOrderId\":\"" + cid + "\"}}");
      }
      Pos x{nextPosition++, p["symbolId"].integer().value_or(0), p["volume"].integer().value_or(0),
            int(p["tradeSide"].integer().value_or(1)), cid, "1.10535"};
      positions.push_back(x);
      if (silent)
        return; // filled, but the reply is lost
      reply(2126, m->id, "{\"ctidTraderAccountId\":111,\"executionType\":2,\"order\":{\"orderId\":1,\"orderType\":1,\"clientOrderId\":\"" + cid + "\"}}");
      reply(2126, "", "{\"ctidTraderAccountId\":111,\"executionType\":3,\"order\":{\"orderId\":1,\"orderType\":1,\"executionPrice\":1.10535,\"clientOrderId\":\"" +
                          cid + "\"},\"position\":" + positionJson(x) + "}");
      return;
    }
    case 2111: {
      long long id = p["positionId"].integer().value_or(0);
      for (size_t i = 0; i < positions.size(); i++)
        if (positions[i].id == id) {
          assert(p["volume"].integer().value_or(0) == positions[i].volume);
          positions.erase(positions.begin() + long(i));
          return reply(2126, m->id, "{\"ctidTraderAccountId\":111,\"executionType\":3,\"order\":{\"orderId\":9,\"closingOrder\":true},\"position\":{\"positionId\":" +
                                        std::to_string(id) + "}}");
        }
      return reply(2142, m->id, R"({"errorCode":"POSITION_NOT_FOUND","description":"Position not found"})");
    }
    case 2110:
      return reply(2126, m->id, "{\"ctidTraderAccountId\":111,\"executionType\":4,\"position\":{\"positionId\":" +
                                    std::to_string(p["positionId"].integer().value_or(0)) + "}}");
    case 2108: {
      long long id = p["orderId"].integer().value_or(0);
      for (size_t i = 0; i < orders.size(); i++)
        if (orders[i].id == id)
          orders.erase(orders.begin() + long(i));
      return reply(2126, m->id, "{\"ctidTraderAccountId\":111,\"executionType\":5,\"order\":{\"orderId\":" +
                                    std::to_string(id) + "}}");
    }
    }
  }
  int count(int type) const {
    int n = 0;
    for (auto &t : seen)
      n += ctrader::parse(t)->type == type;
    return n;
  }
  const Value *last(int type, Value &store) const {
    for (auto it = seen.rbegin(); it != seen.rend(); ++it) {
      auto m = ctrader::parse(*it);
      if (m->type == type) {
        store = m->payload;
        return &store;
      }
    }
    return nullptr;
  }
};
struct FakeSocket : Socket {
  Server *s;
  explicit FakeSocket(Server *server) : s(server) {}
  bool send(const std::string &text) override {
    if (!s->alive)
      return false;
    s->receive(text);
    return true;
  }
  Result receive(std::string &out) override {
    if (!s->out.empty()) {
      out = s->out.front();
      s->out.pop_front();
      return Result::Message;
    }
    return s->alive ? Result::Waiting : Result::Closed;
  }
};

std::uint64_t now = 1700000000000ULL; // ms
Server server;
int connects = 0;
bool lastLive = false;
CtraderBroker broker(
    [](bool live) -> std::unique_ptr<Socket> {
      connects++;
      lastLive = live;
      server.alive = true;
      return std::make_unique<FakeSocket>(&server);
    },
    [] { return now; }, [] { return true; }, [] { return 0x80000000u; });
void run(int steps, std::uint64_t dt = 100) {
  for (int i = 0; i < steps; i++) {
    broker.step();
    now += dt;
  }
}
Broker::Login login(const char *account, const char *secret = "secret", bool live = false) {
  Broker::Login l;
  l.live = live;
  l.account = account;
  l.clientId = "good-id";
  l.clientSecret = Secret(secret);
  l.token = Secret("token-abc");
  return l;
}

int main() {
  using vt::oanda::NewOrder;
  // Conversions.
  assert(ctrader::fromRaw(110521, 5) == 110521 && ctrader::fromRaw(265012000, 2) == 265012);
  assert(ctrader::fromRaw(15051200, 3) == 150512 && ctrader::toRaw(100, 2) == 100000);
  assert(ctrader::cents(100000000000LL, 8) == 100000 && ctrader::cents(-42, 2) == -42 && ctrader::cents(5, 0) == 500);
  assert(ctrader::priceText(2100046, 2, 1) == "21000.5" && ctrader::priceText(110435, 5, 5) == "1.10435");
  assert(ctrader::periodOf(0) == 1 && ctrader::periodOf(2) == 7 && ctrader::periodOf(8) == 14);
  assert(ctrader::refusal("CH_ACCESS_TOKEN_INVALID") && !ctrader::refusal("NOT_ENOUGH_MONEY"));

  // Wrong secret: refused, and no retries afterwards.
  broker.signIn(login("5123456", "wrong"));
  run(20);
  auto v = broker.view();
  assert(v.state == Broker::State::Refused && v.message.find("incorrect") != std::string::npos);
  int before = connects;
  run(300);
  assert(connects == before);

  // An account number that isn't on the token.
  broker.signIn(login("424242"));
  run(20);
  assert(broker.view().state == Broker::State::Refused &&
         broker.view().message.find("not on this token") != std::string::npos);

  // Sign in to the demo account.
  broker.signIn(login("5123456"));
  run(10);
  v = broker.view();
  assert(v.state == Broker::State::Online && !lastLive);
  assert(v.venue == "IC Markets cTrader demo" && v.account.id == "5123456" && v.account.currency == "USD");
  assert(v.account.balance == 100000); // $1,000.00 from moneyDigits 8
  assert(v.quotes[0].bid == 110521 && v.quotes[0].ask == 110535);
  assert(v.quotes[10].bid == 265012 && v.quotes[10].ask == 265042); // gold 2650.12
  assert(v.quotes[11].bid == 2100045 && v.quotes[11].ask == 2100160); // USTEC as the Nasdaq
  assert(v.quotes[1].bid == 0); // no GBPUSD price yet
  // Chart candles: low + deltas.
  broker.watch(0, 1);
  run(5);
  v = broker.view();
  assert(v.candleSymbol == 0 && v.candleFrame == 1 && v.candles.size() == 50);
  assert(v.candles[0].l == 110500 && v.candles[0].o == 110510 && v.candles[0].h == 110560 && v.candles[0].c == 110540);
  assert(v.candles[0].time == 28333333LL * 60);
  Value req;
  assert(server.last(2137, req) && (*server.last(2137, req))["period"].integer() == 5);
  // Closed trades from deals: only the closing one, net of swap and commission.
  v = broker.view();
  assert(v.closed.size() == 1 && v.closed[0].id == "800" && v.closed[0].realized == 188 &&
         v.closed[0].price == 110400 && v.closed[0].closePrice == 110600 && v.closed[0].units == 1000);

  // Market buy of 0.01 lot EURUSD: volume from the broker's lot size, stops relative.
  Broker::Command c;
  c.kind = c.Order;
  c.order.symbol = 0, c.order.units = 1000, c.order.size = 1, c.order.sl = 110435, c.order.tp = 110735;
  std::string why;
  assert(broker.submit(c, why));
  assert(!broker.submit(c, why) && why.find("Still working") != std::string::npos);
  auto seq = broker.view().resultSeq;
  run(5);
  v = broker.view();
  assert(!v.busy && v.resultSeq == seq + 1 && v.resultOk && v.result.find("Filled at 1.10535") == 0);
  const Value *o = server.last(2106, req);
  assert(o && (*o)["volume"].integer() == 100000 && (*o)["orderType"].integer() == 1 &&
         (*o)["tradeSide"].integer() == 1 && (*o)["relativeStopLoss"].integer() == 100 &&
         (*o)["relativeTakeProfit"].integer() == 200 && (*o)["label"].str().rfind("vt4-", 0) == 0);
  run(35); // reconcile and P/L refresh
  v = broker.view();
  assert(v.trades.size() == 1 && v.trades[0].id == "900" && v.trades[0].units == 1000 &&
         v.trades[0].price == 110535 && v.trades[0].sl == 110435 && v.trades[0].unrealized == -42);
  assert(v.account.nav == 100000 - 42 && v.account.marginUsed == 216 && v.pending.empty());
  // Gold: 0.01 lot = 1 oz = 100 volume. The Nasdaq: 0.01 lot is below its 0.10 minimum.
  c.order = NewOrder{};
  c.order.symbol = 10, c.order.units = 1, c.order.size = 1;
  assert(broker.submit(c, why));
  run(5);
  assert(server.last(2106, req) && (*server.last(2106, req))["volume"].integer() == 100);
  c.order.symbol = 11, c.order.units = 0, c.order.size = 1;
  c.order.units = 1; // direction
  int orders = server.count(2106);
  assert(broker.submit(c, why));
  run(3);
  v = broker.view();
  assert(server.count(2106) == orders && !v.resultOk && v.result.find("minimum of 0.10 lots") != std::string::npos);
  // A gold buy limit: absolute prices in the broker's decimals.
  c.order = NewOrder{};
  c.order.type = NewOrder::Limit, c.order.symbol = 10, c.order.units = 1, c.order.size = 2;
  c.order.price = 264000, c.order.sl = 263000, c.order.expiry = 1700003600;
  assert(broker.submit(c, why));
  run(5);
  o = server.last(2106, req);
  assert((*o)["orderType"].integer() == 2 && (*o)["limitPrice"].str() == "2640.00" &&
         (*o)["stopLoss"].str() == "2630.00" && (*o)["expirationTimestamp"].integer() == 1700003600000LL &&
         (*o)["volume"].integer() == 200);
  v = broker.view();
  assert(v.resultOk && v.result.find("is pending") != std::string::npos);
  run(35);
  v = broker.view();
  assert(v.pending.size() == 1 && v.pending[0].type == "LIMIT" && v.pending[0].price == 264000 && v.pending[0].units == 2);
  // Cancel it.
  c = Broker::Command{};
  c.kind = c.Cancel, c.id = v.pending[0].id;
  assert(broker.submit(c, why));
  run(5);
  assert(broker.view().resultOk && server.orders.empty());
  // Amend the EURUSD position's stop.
  c = Broker::Command{};
  c.kind = c.Modify, c.id = "900", c.sl = 110400, c.order.symbol = 0;
  assert(broker.submit(c, why));
  run(5);
  o = server.last(2110, req);
  assert((*o)["positionId"].integer() == 900 && (*o)["stopLoss"].str() == "1.10400" && !(*o).has("takeProfit"));
  assert(broker.view().resultOk);
  // Close it in full.
  c = Broker::Command{};
  c.kind = c.Close, c.id = "900";
  assert(broker.submit(c, why));
  run(5);
  v = broker.view();
  assert(v.resultOk && v.result == "Closed position 900");
  // A rejection is reported, not retried.
  server.rejectOrders = true;
  c = Broker::Command{};
  c.kind = c.Order, c.order.symbol = 0, c.order.units = 1000, c.order.size = 1;
  orders = server.count(2106);
  assert(broker.submit(c, why));
  run(30);
  v = broker.view();
  assert(!v.resultOk && v.result == "Not enough money" && server.count(2106) == orders + 1);
  server.rejectOrders = false;
  // A lost reply: after 20 s the account is reconciled and the position found by its label.
  server.silent = true;
  c.order.clientId = "ea-1700000000-7";
  orders = server.count(2106);
  assert(broker.submit(c, why));
  run(10);
  assert(broker.view().busy);
  run(220);
  v = broker.view();
  assert(!v.busy && v.resultOk && v.result.find("found by its ID") != std::string::npos);
  assert(server.count(2106) == orders + 1); // sent exactly once
  server.silent = false;
  // Heartbeats keep the connection open.
  int beats = server.heartbeats;
  run(250);
  assert(server.heartbeats > beats);
  // The connection drops: a command in flight is reported unknown, then it reconnects.
  server.silent = true;
  c.order.clientId.clear();
  assert(broker.submit(c, why));
  run(2);
  server.alive = false;
  run(3);
  v = broker.view();
  assert(v.state == Broker::State::Retrying && !v.busy && v.result.find("outcome unknown") != std::string::npos);
  server.silent = false;
  before = connects;
  run(400);
  v = broker.view();
  assert(connects > before && v.state == Broker::State::Online && v.quotes[0].bid == 110521);
  // Token revoked: refused, no retries.
  server.reply(2147, "", R"({"ctidTraderAccountIds":[111],"reason":"revoked"})");
  run(3);
  assert(broker.view().state == Broker::State::Refused);
  before = connects;
  run(300);
  assert(connects == before);
  // A live account signs in read-only.
  broker.signIn(login("9999", "secret", true));
  run(10);
  v = broker.view();
  assert(v.state == Broker::State::Online && v.live && lastLive && v.venue == "IC Markets cTrader live");
  assert(!broker.submit(c, why) && why.find("Live trading is off") == 0);
  // Signing out clears everything.
  broker.signOut();
  run(3);
  v = broker.view();
  assert(v.state == Broker::State::Off && v.trades.empty() && v.quotes[0].bid == 0);
  std::puts("ctrader: PASS");
}
