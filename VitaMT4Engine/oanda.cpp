#include "oanda.hpp"
#include <cstdio>
namespace vt::oanda {
using json::Value;
namespace {
constexpr const char *instruments[instrumentCount] = {
    "EUR_USD", "GBP_USD", "AUD_USD", "USD_CAD", "USD_CHF", "EUR_GBP",
    "USD_JPY", "NZD_USD", "EUR_JPY", "GBP_JPY", "XAU_USD", "NAS100_USD"};
// Our points (engine.hpp specs) and the most decimals OANDA accepts in a price.
constexpr int digits[instrumentCount] = {5, 5, 5, 5, 5, 5, 3, 5, 3, 3, 2, 2};
constexpr int sendDigits[instrumentCount] = {5, 5, 5, 5, 5, 5, 3, 5, 3, 3, 2, 1};
std::string base(const std::string &account) {
  return "/v3/accounts/" + account;
}
// An account or trade ID may only hold characters OANDA uses, so nothing
// read from a response or typed by the user can change the request path.
bool safeId(const std::string &s) {
  if (s.empty() || s.size() > 64)
    return false;
  for (char c : s)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
          (c >= 'A' && c <= 'Z') || c == '-' || c == '_' || c == '.' ||
          c == '@'))
      return false;
  return true;
}
std::optional<std::int64_t> price(const Value &v, int symbol) {
  return json::fixed(v.str(), digitsOf(symbol));
}
// A price in points as text with no more decimals than OANDA allows.
std::string priceText(std::int64_t p, int symbol) {
  int ours = digitsOf(symbol);
  int send = symbol >= 0 && symbol < instrumentCount ? sendDigits[symbol] : ours;
  std::int64_t div = 1;
  for (int i = send; i < ours; i++)
    div *= 10;
  std::int64_t r = (p + (p >= 0 ? div / 2 : -div / 2)) / div;
  return json::decimal(r, send);
}
std::int64_t money(const Value &v) {
  return json::fixed(v.str(), 2).value_or(0);
}
// UNIX datetime format: "1700000000.000000000" -> seconds.
std::int64_t when(const Value &v) {
  const std::string &s = v.str();
  auto dot = s.find('.');
  return json::fixed(dot == std::string::npos ? s : s.substr(0, dot), 0)
      .value_or(0);
}
std::string rfc3339(std::int64_t t) {
  std::int64_t days = t >= 0 ? t / 86400 : (t - 86399) / 86400;
  std::int64_t secs = t - days * 86400;
  // Howard Hinnant's civil_from_days.
  std::int64_t z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097;
  std::int64_t doe = z - era * 146097;
  std::int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  std::int64_t y = yoe + era * 400, doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  std::int64_t mp = (5 * doy + 2) / 153, d = doy - (153 * mp + 2) / 5 + 1;
  std::int64_t m = mp + (mp < 10 ? 3 : -9);
  y += m <= 2;
  char out[96];
  std::snprintf(out, sizeof out, "%04lld-%02lld-%02lldT%02lld:%02lld:%02lldZ",
                (long long)y, (long long)m, (long long)d,
                (long long)(secs / 3600), (long long)(secs / 60 % 60),
                (long long)(secs % 60));
  return out;
}
std::optional<Value> body(const std::string &text) { return json::parse(text); }
bool ok(const Response &r) { return r.transportError.empty() && r.status / 100 == 2; }
template <class T> Result<T> fail(const Response &r) {
  Result<T> out;
  out.error = describe(r);
  out.status = r.status;
  out.network = !r.transportError.empty();
  out.refused = !out.network && (r.status == 401 || r.status == 403);
  return out;
}
template <class T> Result<T> bad() {
  Result<T> out;
  out.error = "Unexpected reply from OANDA";
  return out;
}
Trade trade(const Value &t) {
  Trade out;
  out.id = t["id"].str();
  out.instrument = t["instrument"].str();
  out.clientId = t["clientExtensions"]["id"].str();
  out.symbol = symbolOf(out.instrument);
  out.units = json::fixed(t["currentUnits"].str(), 0).value_or(0);
  if (out.units == 0)
    out.units = json::fixed(t["initialUnits"].str(), 0).value_or(0);
  int s = out.symbol;
  out.price = price(t["price"], s).value_or(0);
  out.sl = price(t["stopLossOrder"]["price"], s).value_or(0);
  out.tp = price(t["takeProfitOrder"]["price"], s).value_or(0);
  out.trail = price(t["trailingStopLossOrder"]["distance"], s).value_or(0);
  out.unrealized = money(t["unrealizedPL"]);
  out.realized = money(t["realizedPL"]);
  out.openTime = when(t["openTime"]);
  out.closeTime = when(t["closeTime"]);
  out.closePrice = price(t["averageClosePrice"], s).value_or(0);
  return out;
}
} // namespace

int digitsOf(int symbol) {
  return symbol >= 0 && symbol < instrumentCount ? digits[symbol] : 5;
}
const char *restHost(Env e) {
  return e == Env::Live ? "https://api-fxtrade.oanda.com"
                        : "https://api-fxpractice.oanda.com";
}
std::string instrumentOf(int symbol) {
  return symbol >= 0 && symbol < instrumentCount ? instruments[symbol] : "";
}
int symbolOf(const std::string &instrument) {
  for (int i = 0; i < instrumentCount; i++)
    if (instrument == instruments[i])
      return i;
  return -1;
}
const char *granularityOf(int frame) {
  static const char *g[] = {"M1", "M5", "M15", "M30", "H1", "H4", "D", "W", "M"};
  return frame >= 0 && frame < 9 ? g[frame] : "H1";
}

Request listAccounts() { return {"GET", "/v3/accounts", ""}; }
Request summary(const std::string &a) { return {"GET", base(a) + "/summary", ""}; }
Request pricing(const std::string &a, const std::vector<int> &symbols) {
  std::string list;
  for (int s : symbols) {
    std::string name = instrumentOf(s);
    if (name.empty())
      continue;
    if (!list.empty())
      list += "%2C";
    list += name;
  }
  return {"GET", base(a) + "/pricing?instruments=" + list, ""};
}
Request candles(const std::string &a, int symbol, int frame, int count) {
  if (count < 1)
    count = 1;
  if (count > 5000)
    count = 5000;
  return {"GET",
          base(a) + "/instruments/" + instrumentOf(symbol) +
              "/candles?price=M&granularity=" + granularityOf(frame) +
              "&count=" + std::to_string(count),
          ""};
}
Request openTrades(const std::string &a) { return {"GET", base(a) + "/openTrades", ""}; }
Request pendingOrders(const std::string &a) {
  return {"GET", base(a) + "/pendingOrders", ""};
}
Request closedTrades(const std::string &a, int count) {
  if (count < 1 || count > 500)
    count = 50;
  return {"GET", base(a) + "/trades?state=CLOSED&count=" + std::to_string(count), ""};
}
Request createOrder(const std::string &a, const NewOrder &o) {
  std::string b = "{\"order\":{\"type\":\"";
  b += o.type == NewOrder::Market ? "MARKET" : o.type == NewOrder::Limit ? "LIMIT" : "STOP";
  b += "\",\"instrument\":" + json::quote(instrumentOf(o.symbol));
  b += ",\"units\":\"" + std::to_string(o.units) + "\"";
  if (o.type == NewOrder::Market)
    b += ",\"timeInForce\":\"FOK\"";
  else {
    b += ",\"price\":\"" + priceText(o.price, o.symbol) + "\"";
    if (o.expiry > 0)
      b += ",\"timeInForce\":\"GTD\",\"gtdTime\":\"" + rfc3339(o.expiry) + "\"";
    else
      b += ",\"timeInForce\":\"GTC\"";
  }
  b += ",\"positionFill\":\"DEFAULT\"";
  if (o.sl > 0)
    b += ",\"stopLossOnFill\":{\"price\":\"" + priceText(o.sl, o.symbol) +
         "\",\"timeInForce\":\"GTC\"}";
  if (o.tp > 0)
    b += ",\"takeProfitOnFill\":{\"price\":\"" + priceText(o.tp, o.symbol) +
         "\",\"timeInForce\":\"GTC\"}";
  if (o.trail > 0)
    b += ",\"trailingStopLossOnFill\":{\"distance\":\"" +
         priceText(o.trail, o.symbol) + "\",\"timeInForce\":\"GTC\"}";
  if (!o.clientId.empty())
    b += ",\"clientExtensions\":{\"id\":" + json::quote(o.clientId) +
         ",\"tag\":\"vt4\"},\"tradeClientExtensions\":{\"id\":" +
         json::quote(o.clientId) + ",\"tag\":\"vt4\"}";
  b += "}}";
  return {"POST", base(a) + "/orders", b};
}
Request lookup(const std::string &a, const std::string &clientId) {
  return {"GET", base(a) + "/orders/@" + clientId, ""};
}
Request closeTrade(const std::string &a, const std::string &t, std::int64_t units) {
  std::string u = units > 0 ? "\"" + std::to_string(units) + "\"" : "\"ALL\"";
  return {"PUT", base(a) + "/trades/" + t + "/close", "{\"units\":" + u + "}"};
}
Request setTradeLevels(const std::string &a, const std::string &t, std::int64_t sl,
                       std::int64_t tp, int symbol) {
  auto level = [symbol](std::int64_t p) {
    return p > 0 ? "{\"price\":\"" + priceText(p, symbol) +
                       "\",\"timeInForce\":\"GTC\"}"
                 : std::string("null");
  };
  return {"PUT", base(a) + "/trades/" + t + "/orders",
          "{\"stopLoss\":" + level(sl) + ",\"takeProfit\":" + level(tp) + "}"};
}
Request cancelOrder(const std::string &a, const std::string &o) {
  return {"PUT", base(a) + "/orders/" + o + "/cancel", ""};
}

std::optional<std::vector<std::string>> parseAccounts(const std::string &text) {
  auto v = body(text);
  if (!v || (*v)["accounts"].type != Value::Array)
    return std::nullopt;
  std::vector<std::string> out;
  for (auto &a : (*v)["accounts"].items)
    if (safeId(a["id"].str()))
      out.push_back(a["id"].str());
  return out;
}
std::optional<Account> parseSummary(const std::string &text) {
  auto v = body(text);
  if (!v)
    return std::nullopt;
  const Value &a = (*v)["account"];
  if (a.type != Value::Object || !safeId(a["id"].str()) ||
      !json::fixed(a["balance"].str(), 2))
    return std::nullopt;
  Account out;
  out.id = a["id"].str();
  out.currency = a["currency"].str();
  out.alias = a["alias"].str();
  out.balance = money(a["balance"]);
  out.nav = money(a["NAV"]);
  out.unrealized = money(a["unrealizedPL"]);
  out.marginUsed = money(a["marginUsed"]);
  out.marginAvailable = money(a["marginAvailable"]);
  out.openTrades = int(a["openTradeCount"].integer().value_or(0));
  out.pendingOrders = int(a["pendingOrderCount"].integer().value_or(0));
  out.lastTransactionID = (*v)["lastTransactionID"].str();
  out.hedging = a["hedgingEnabled"].boolean;
  return out;
}
std::optional<std::vector<Quote>> parsePricing(const std::string &text) {
  auto v = body(text);
  if (!v || (*v)["prices"].type != Value::Array)
    return std::nullopt;
  std::vector<Quote> out;
  for (auto &p : (*v)["prices"].items) {
    Quote q;
    q.symbol = symbolOf(p["instrument"].str());
    auto bid = price(p["bids"][0]["price"], q.symbol);
    auto ask = price(p["asks"][0]["price"], q.symbol);
    if (!bid)
      bid = price(p["closeoutBid"], q.symbol);
    if (!ask)
      ask = price(p["closeoutAsk"], q.symbol);
    if (q.symbol < 0 || !bid || !ask || *bid <= 0 || *ask < *bid)
      continue;
    q.bid = *bid;
    q.ask = *ask;
    q.tradeable = p.has("tradeable") ? p["tradeable"].boolean
                                     : p["status"].str() == "tradeable";
    q.time = when(p["time"]);
    out.push_back(q);
  }
  return out;
}
std::optional<std::vector<Candle>> parseCandles(const std::string &text, int symbol) {
  auto v = body(text);
  if (!v || (*v)["candles"].type != Value::Array)
    return std::nullopt;
  std::vector<Candle> out;
  for (auto &c : (*v)["candles"].items) {
    const Value &m = c["mid"];
    auto o = price(m["o"], symbol), h = price(m["h"], symbol), l = price(m["l"], symbol),
         cl = price(m["c"], symbol);
    if (!o || !h || !l || !cl || *l > *h || *o < *l || *o > *h || *cl < *l || *cl > *h)
      return std::nullopt;
    Candle k;
    k.time = when(c["time"]);
    k.o = *o, k.h = *h, k.l = *l, k.c = *cl;
    k.complete = c["complete"].boolean;
    if (!out.empty() && k.time <= out.back().time)
      return std::nullopt;
    out.push_back(k);
  }
  return out;
}
std::optional<std::vector<Trade>> parseTrades(const std::string &text) {
  auto v = body(text);
  if (!v || (*v)["trades"].type != Value::Array)
    return std::nullopt;
  std::vector<Trade> out;
  for (auto &t : (*v)["trades"].items) {
    Trade k = trade(t);
    if (!safeId(k.id) || k.price <= 0)
      continue;
    out.push_back(k);
  }
  return out;
}
std::optional<std::vector<Pending>> parsePending(const std::string &text) {
  auto v = body(text);
  if (!v || (*v)["orders"].type != Value::Array)
    return std::nullopt;
  std::vector<Pending> out;
  for (auto &o : (*v)["orders"].items) {
    std::string type = o["type"].str();
    // Stop loss, take profit and trailing orders belong to trades.
    if (type != "LIMIT" && type != "STOP" && type != "MARKET_IF_TOUCHED")
      continue;
    Pending p;
    p.id = o["id"].str();
    p.type = type;
    p.instrument = o["instrument"].str();
    p.symbol = symbolOf(p.instrument);
    p.units = json::fixed(o["units"].str(), 0).value_or(0);
    p.price = price(o["price"], p.symbol).value_or(0);
    p.sl = price(o["stopLossOnFill"]["price"], p.symbol).value_or(0);
    p.tp = price(o["takeProfitOnFill"]["price"], p.symbol).value_or(0);
    if (safeId(p.id))
      out.push_back(p);
  }
  return out;
}

bool ambiguous(const Response &r) {
  return !r.transportError.empty() || r.status == 0 || r.status >= 500;
}
std::string describe(const Response &r) {
  if (!r.transportError.empty())
    return "Network: " + r.transportError;
  if (r.status == 401)
    return "OANDA refused the token (401). Check the token and the environment.";
  if (r.status == 403)
    return "This token can't use that account (403).";
  if (r.status == 429)
    return "OANDA rate limit reached; try again in a moment.";
  if (r.status >= 500)
    return "OANDA server error " + std::to_string(r.status) + ".";
  std::string message;
  if (auto v = body(r.body)) {
    message = (*v)["errorMessage"].str();
    std::string reason = (*v)["orderRejectTransaction"]["rejectReason"].str();
    if (!reason.empty())
      message += (message.empty() ? "" : " (") + reason + (message.empty() ? "" : ")");
  }
  if (message.size() > 160)
    message.resize(160);
  return "OANDA " + std::to_string(r.status) + (message.empty() ? "" : ": " + message);
}

OrderResult parseOrder(const Response &r, int symbol) {
  OrderResult out;
  if (ambiguous(r)) {
    out.outcome = Outcome::Unknown;
    out.message = describe(r);
    return out;
  }
  auto v = body(r.body);
  if (r.status != 201 || !v) {
    out.outcome = r.status == 201 ? Outcome::Unknown : Outcome::Rejected;
    out.message = r.status == 201 ? "Unreadable order reply" : describe(r);
    return out;
  }
  const Value &create = (*v)["orderCreateTransaction"];
  const Value &fill = (*v)["orderFillTransaction"];
  const Value &cancel = (*v)["orderCancelTransaction"];
  out.orderId = create["id"].str();
  if (fill.type == Value::Object) {
    out.outcome = Outcome::Filled;
    out.tradeId = fill["tradeOpened"]["tradeID"].str();
    out.price = price(fill["price"], symbol).value_or(0);
  } else if (cancel.type == Value::Object) {
    out.outcome = Outcome::Cancelled;
    out.message = cancel["reason"].str();
  } else if (create.type == Value::Object)
    out.outcome = Outcome::Pending;
  else {
    out.outcome = Outcome::Unknown;
    out.message = "Order reply had no transaction";
  }
  return out;
}
OrderResult parseLookup(const Response &r) {
  OrderResult out;
  if (r.status == 404 && r.transportError.empty()) {
    out.outcome = Outcome::NotFound;
    out.message = "OANDA has no order with this ID: it was not placed.";
    return out;
  }
  auto v = ok(r) ? body(r.body) : std::nullopt;
  if (!v || (*v)["order"].type != Value::Object) {
    out.outcome = Outcome::Unknown;
    out.message = describe(r);
    return out;
  }
  const Value &o = (*v)["order"];
  out.orderId = o["id"].str();
  std::string state = o["state"].str();
  if (state == "FILLED") {
    out.outcome = Outcome::Filled;
    out.tradeId = o["tradeOpenedID"].str();
  } else if (state == "PENDING" || state == "TRIGGERED")
    out.outcome = Outcome::Pending;
  else if (state == "CANCELLED") {
    out.outcome = Outcome::Cancelled;
    out.message = "Cancelled by OANDA";
  } else
    out.outcome = Outcome::Unknown;
  return out;
}
std::string newClientId(std::int64_t now) {
  static unsigned counter = 0;
  return "vt4-" + std::to_string(now) + "-" + std::to_string(++counter);
}

Result<Account> getSummary(Transport &t, const std::string &account) {
  if (!safeId(account))
    return bad<Account>();
  Response r = t.send(summary(account));
  if (!ok(r))
    return fail<Account>(r);
  Result<Account> out;
  out.value = parseSummary(r.body);
  if (!out.value)
    out.error = "Unexpected reply from OANDA";
  return out;
}
Result<Account> login(Transport &t, const std::string &preferred) {
  Response r = t.send(listAccounts());
  if (!ok(r))
    return fail<Account>(r);
  auto ids = parseAccounts(r.body);
  if (!ids)
    return bad<Account>();
  if (ids->empty()) {
    Result<Account> out;
    out.error = "This token has no v20 accounts.";
    out.refused = true;
    return out;
  }
  std::string pick = ids->front();
  if (!preferred.empty()) {
    bool found = false;
    for (auto &id : *ids)
      found |= id == preferred;
    if (!found) {
      Result<Account> out;
      out.error = "Account " + preferred.substr(0, 40) + " is not on this token.";
      out.refused = true;
      return out;
    }
    pick = preferred;
  }
  return getSummary(t, pick);
}
Result<std::vector<Quote>> getPricing(Transport &t, const std::string &a,
                                      const std::vector<int> &symbols) {
  if (!safeId(a))
    return bad<std::vector<Quote>>();
  Response r = t.send(pricing(a, symbols));
  if (!ok(r))
    return fail<std::vector<Quote>>(r);
  Result<std::vector<Quote>> out;
  out.value = parsePricing(r.body);
  if (!out.value)
    out.error = "Unexpected reply from OANDA";
  return out;
}
Result<std::vector<Candle>> getCandles(Transport &t, const std::string &a, int symbol,
                                       int frame, int count) {
  if (!safeId(a) || instrumentOf(symbol).empty())
    return bad<std::vector<Candle>>();
  Response r = t.send(candles(a, symbol, frame, count));
  if (!ok(r))
    return fail<std::vector<Candle>>(r);
  Result<std::vector<Candle>> out;
  out.value = parseCandles(r.body, symbol);
  if (!out.value)
    out.error = "Unexpected reply from OANDA";
  return out;
}
Result<std::vector<Trade>> getOpenTrades(Transport &t, const std::string &a) {
  if (!safeId(a))
    return bad<std::vector<Trade>>();
  Response r = t.send(openTrades(a));
  if (!ok(r))
    return fail<std::vector<Trade>>(r);
  Result<std::vector<Trade>> out;
  out.value = parseTrades(r.body);
  if (!out.value)
    out.error = "Unexpected reply from OANDA";
  return out;
}
Result<std::vector<Pending>> getPending(Transport &t, const std::string &a) {
  if (!safeId(a))
    return bad<std::vector<Pending>>();
  Response r = t.send(pendingOrders(a));
  if (!ok(r))
    return fail<std::vector<Pending>>(r);
  Result<std::vector<Pending>> out;
  out.value = parsePending(r.body);
  if (!out.value)
    out.error = "Unexpected reply from OANDA";
  return out;
}
Result<std::vector<Trade>> getClosed(Transport &t, const std::string &a, int count) {
  if (!safeId(a))
    return bad<std::vector<Trade>>();
  Response r = t.send(closedTrades(a, count));
  if (!ok(r))
    return fail<std::vector<Trade>>(r);
  Result<std::vector<Trade>> out;
  out.value = parseTrades(r.body);
  if (!out.value)
    out.error = "Unexpected reply from OANDA";
  return out;
}
OrderResult placeOrder(Transport &t, const std::string &a, NewOrder o,
                       std::int64_t now) {
  OrderResult out;
  if (o.units == 0 && o.size > 0) {
    out.outcome = Outcome::Rejected;
    out.message = "Volume is below one unit at OANDA: raise it";
    return out;
  }
  if (!safeId(a) || instrumentOf(o.symbol).empty() || o.units == 0 ||
      (o.type != NewOrder::Market && o.price <= 0)) {
    out.outcome = Outcome::Rejected;
    out.message = "Order is incomplete";
    return out;
  }
  if (o.clientId.empty())
    o.clientId = newClientId(now);
  if (!safeId(o.clientId)) {
    out.outcome = Outcome::Rejected;
    out.message = "Bad client order ID";
    return out;
  }
  out = parseOrder(t.send(createOrder(a, o)), o.symbol);
  if (out.outcome == Outcome::Unknown) {
    std::string first = out.message;
    out = parseLookup(t.send(lookup(a, o.clientId)));
    if (out.outcome == Outcome::Unknown)
      out.message = "Outcome unknown (" + first +
                    "). Check open trades before trying again; ID " + o.clientId;
  }
  return out;
}
namespace {
Result<bool> write(Transport &t, const Request &q) {
  Response r = t.send(q);
  Result<bool> out;
  out.status = r.status;
  out.network = !r.transportError.empty();
  out.refused = !out.network && (r.status == 401 || r.status == 403);
  if (ok(r))
    out.value = true;
  else
    out.error = ambiguous(r) ? describe(r) + " Outcome unknown; refreshing." : describe(r);
  return out;
}
} // namespace
Result<bool> closeTradeUnits(Transport &t, const std::string &a, const std::string &id,
                             std::int64_t units) {
  if (!safeId(a) || !safeId(id) || units < 0)
    return bad<bool>();
  return write(t, closeTrade(a, id, units));
}
Result<bool> modifyTrade(Transport &t, const std::string &a, const std::string &id,
                         std::int64_t sl, std::int64_t tp, int symbol) {
  if (!safeId(a) || !safeId(id) || sl < 0 || tp < 0)
    return bad<bool>();
  return write(t, setTradeLevels(a, id, sl, tp, symbol));
}
Result<bool> cancel(Transport &t, const std::string &a, const std::string &id) {
  if (!safeId(a) || !safeId(id))
    return bad<bool>();
  return write(t, cancelOrder(a, id));
}
} // namespace vt::oanda
