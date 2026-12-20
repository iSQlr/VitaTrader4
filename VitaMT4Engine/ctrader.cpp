#include "ctrader.hpp"
#include <algorithm>
namespace vt::ctrader {
namespace {
std::string num(std::int64_t v) { return std::to_string(v); }
std::int64_t pow10(int n) {
  std::int64_t r = 1;
  while (n-- > 0)
    r *= 10;
  return r;
}
} // namespace
const char *host(bool live) {
  return live ? "wss://live.ctraderapi.com:5036" : "wss://demo.ctraderapi.com:5036";
}
std::optional<Message> parse(const std::string &text) {
  auto v = json::parse(text);
  if (!v || v->type != json::Value::Object)
    return std::nullopt;
  auto t = (*v)["payloadType"].integer();
  if (!t)
    return std::nullopt;
  Message m;
  m.type = int(*t);
  m.id = (*v)["clientMsgId"].str();
  for (auto &kv : v->members)
    if (kv.first == "payload")
      m.payload = std::move(kv.second);
  return m;
}
std::string request(int type, const std::string &id, const std::string &payload) {
  std::string out = "{";
  if (!id.empty())
    out += "\"clientMsgId\":" + json::quote(id) + ",";
  return out + "\"payloadType\":" + num(type) + ",\"payload\":" + (payload.empty() ? "{}" : payload) + "}";
}
std::string appAuth(const std::string &clientId, const std::string &secret) {
  return "{\"clientId\":" + json::quote(clientId) + ",\"clientSecret\":" + json::quote(secret) + "}";
}
std::string accounts(const std::string &token) { return "{\"accessToken\":" + json::quote(token) + "}"; }
std::string accountAuth(std::int64_t account, const std::string &token) {
  return "{\"ctidTraderAccountId\":" + num(account) + ",\"accessToken\":" + json::quote(token) + "}";
}
std::string forAccount(std::int64_t account) { return "{\"ctidTraderAccountId\":" + num(account) + "}"; }
std::string symbolsById(std::int64_t account, const std::vector<std::int64_t> &ids) {
  std::string list;
  for (auto id : ids)
    list += (list.empty() ? "" : ",") + num(id);
  return "{\"ctidTraderAccountId\":" + num(account) + ",\"symbolId\":[" + list + "]}";
}
std::string trendbars(std::int64_t account, std::int64_t symbolId, int period, std::int64_t fromMs,
                      std::int64_t toMs, int count) {
  return "{\"ctidTraderAccountId\":" + num(account) + ",\"fromTimestamp\":" + num(fromMs) +
         ",\"toTimestamp\":" + num(toMs) + ",\"period\":" + num(period) + ",\"symbolId\":" + num(symbolId) +
         ",\"count\":" + num(count) + "}";
}
std::string dealList(std::int64_t account, std::int64_t fromMs, std::int64_t toMs, int maxRows) {
  return "{\"ctidTraderAccountId\":" + num(account) + ",\"fromTimestamp\":" + num(fromMs) +
         ",\"toTimestamp\":" + num(toMs) + ",\"maxRows\":" + num(maxRows) + "}";
}
std::string newOrder(std::int64_t account, const OrderSpec &o) {
  std::string b = "{\"ctidTraderAccountId\":" + num(account) + ",\"symbolId\":" + num(o.symbolId) +
                  ",\"orderType\":" + num(o.type) + ",\"tradeSide\":" + num(o.side) +
                  ",\"volume\":" + num(o.volume);
  if (!o.limitPrice.empty())
    b += ",\"limitPrice\":" + o.limitPrice;
  if (!o.stopPrice.empty())
    b += ",\"stopPrice\":" + o.stopPrice;
  if (!o.stopLoss.empty())
    b += ",\"stopLoss\":" + o.stopLoss;
  if (!o.takeProfit.empty())
    b += ",\"takeProfit\":" + o.takeProfit;
  if (o.relativeStopLoss > 0)
    b += ",\"relativeStopLoss\":" + num(o.relativeStopLoss);
  if (o.relativeTakeProfit > 0)
    b += ",\"relativeTakeProfit\":" + num(o.relativeTakeProfit);
  if (o.trailing)
    b += ",\"trailingStopLoss\":true";
  if (o.expiryMs > 0)
    b += ",\"timeInForce\":1,\"expirationTimestamp\":" + num(o.expiryMs);
  if (!o.label.empty())
    b += ",\"label\":" + json::quote(o.label.substr(0, 100));
  if (!o.clientOrderId.empty())
    b += ",\"clientOrderId\":" + json::quote(o.clientOrderId.substr(0, 50));
  return b + "}";
}
std::string closePosition(std::int64_t account, std::int64_t position, std::int64_t volume) {
  return "{\"ctidTraderAccountId\":" + num(account) + ",\"positionId\":" + num(position) +
         ",\"volume\":" + num(volume) + "}";
}
std::string amendPosition(std::int64_t account, std::int64_t position, const std::string &sl,
                          const std::string &tp) {
  std::string b = "{\"ctidTraderAccountId\":" + num(account) + ",\"positionId\":" + num(position);
  if (!sl.empty())
    b += ",\"stopLoss\":" + sl;
  if (!tp.empty())
    b += ",\"takeProfit\":" + tp;
  return b + "}";
}
std::string cancelOrder(std::int64_t account, std::int64_t order) {
  return "{\"ctidTraderAccountId\":" + num(account) + ",\"orderId\":" + num(order) + "}";
}

std::int64_t fromRaw(std::int64_t raw, int digits) {
  std::int64_t div = pow10(5 - std::min(digits, 5));
  return (raw + div / 2) / div;
}
std::int64_t toRaw(std::int64_t points, int digits) { return points * pow10(5 - std::min(digits, 5)); }
std::string priceText(std::int64_t points, int digits, int brokerDigits) {
  int send = std::max(0, std::min(digits, brokerDigits));
  std::int64_t div = pow10(digits - send);
  std::int64_t r = (points + div / 2) / div;
  return json::decimal(r, send);
}
std::int64_t cents(std::int64_t money, int moneyDigits) {
  if (moneyDigits <= 2)
    return money * pow10(2 - moneyDigits);
  std::int64_t div = pow10(moneyDigits - 2);
  return (money + (money >= 0 ? div / 2 : -div / 2)) / div;
}
std::optional<std::int64_t> pricePoints(const json::Value &v, int digits) {
  if (v.type != json::Value::Number && v.type != json::Value::String)
    return std::nullopt;
  return json::fixed(v.str(), digits);
}
int periodOf(int frame) {
  static const int p[] = {1, 5, 7, 8, 9, 10, 12, 13, 14}; // M1 M5 M15 M30 H1 H4 D1 W1 MN1
  return frame >= 0 && frame < 9 ? p[frame] : 9;
}
std::int64_t frameMinutes(int frame) {
  static const std::int64_t m[] = {1, 5, 15, 30, 60, 240, 1440, 10080, 43200};
  return frame >= 0 && frame < 9 ? m[frame] : 60;
}
std::vector<oanda::Candle> bars(const json::Value &list, int digits, int frame, std::int64_t nowMs) {
  std::vector<oanda::Candle> out;
  for (auto &b : list.items) {
    auto low = b["low"].integer(), min = b["utcTimestampInMinutes"].integer();
    if (!low || !min)
      continue;
    std::int64_t l = *low;
    oanda::Candle c;
    c.time = *min * 60;
    c.l = fromRaw(l, digits);
    c.o = fromRaw(l + b["deltaOpen"].integer().value_or(0), digits);
    c.h = fromRaw(l + b["deltaHigh"].integer().value_or(0), digits);
    c.c = fromRaw(l + b["deltaClose"].integer().value_or(0), digits);
    c.complete = true;
    out.push_back(c);
  }
  std::sort(out.begin(), out.end(), [](auto &a, auto &b) { return a.time < b.time; });
  out.erase(std::unique(out.begin(), out.end(), [](auto &a, auto &b) { return a.time == b.time; }),
            out.end());
  if (!out.empty() && (out.back().time + frameMinutes(frame) * 60) * 1000 > nowMs)
    out.back().complete = false;
  return out;
}
bool refusal(const std::string &code) {
  return code == "CH_CLIENT_AUTH_FAILURE" || code == "CH_CLIENT_NOT_AUTHENTICATED" ||
         code == "CH_ACCESS_TOKEN_INVALID" || code == "OA_AUTH_TOKEN_EXPIRED" ||
         code == "CH_CTID_TRADER_ACCOUNT_NOT_FOUND" || code == "ACCOUNT_NOT_AUTHORIZED" ||
         code == "CH_OA_CLIENT_NOT_FOUND";
}
} // namespace vt::ctrader
