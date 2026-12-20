#pragma once
// cTrader Open API, JSON flavour (port 5036, text WebSocket frames). Builds
// requests and reads replies; no I/O. Field names and payload numbers follow
// Spotware's openapi-proto-messages; the envelope and error format were
// checked against demo.ctraderapi.com.
//
// Units: spot and trendbar prices arrive in 1/100000; we keep prices in each
// symbol's points (10^-digits), so a raw price divides by 10^(5 - digits).
// Volumes are in 0.01 of a unit. Money is scaled by moneyDigits.
#include "json.hpp"
#include "oanda.hpp" // the shared Account, Quote, Candle, Trade and Pending shapes
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
namespace vt::ctrader {
enum Payload {
  ErrorCommon = 50,
  Heartbeat = 51,
  AppAuthReq = 2100,
  AppAuthRes = 2101,
  AccountAuthReq = 2102,
  AccountAuthRes = 2103,
  NewOrderReq = 2106,
  CancelOrderReq = 2108,
  AmendPositionReq = 2110,
  ClosePositionReq = 2111,
  AssetListReq = 2112,
  AssetListRes = 2113,
  SymbolsListReq = 2114,
  SymbolsListRes = 2115,
  SymbolByIdReq = 2116,
  SymbolByIdRes = 2117,
  TraderReq = 2121,
  TraderRes = 2122,
  TraderUpdate = 2123,
  ReconcileReq = 2124,
  ReconcileRes = 2125,
  Execution = 2126,
  SubscribeSpotsReq = 2127,
  SubscribeSpotsRes = 2128,
  Spot = 2131,
  OrderError = 2132,
  DealListReq = 2133,
  DealListRes = 2134,
  TrendbarsReq = 2137,
  TrendbarsRes = 2138,
  Error = 2142,
  TokenInvalidated = 2147,
  ClientDisconnect = 2148,
  AccountsReq = 2149,
  AccountsRes = 2150,
  PnlReq = 2187,
  PnlRes = 2188,
};
enum ExecutionType { Accepted = 2, Filled = 3, Replaced = 4, Cancelled = 5, Expired = 6, Rejected = 7,
                     CancelRejected = 8, PartialFill = 11 };
const char *host(bool live); // "wss://demo.ctraderapi.com:5036"

struct Message {
  int type = 0;
  std::string id; // clientMsgId, empty for events
  json::Value payload;
};
std::optional<Message> parse(const std::string &text);
// One request as text: {"clientMsgId":id,"payloadType":type,"payload":{...}}.
std::string request(int type, const std::string &id, const std::string &payloadJson);

// Requests (payload JSON only; wrap with request()).
std::string appAuth(const std::string &clientId, const std::string &secret);
std::string accounts(const std::string &token);
std::string accountAuth(std::int64_t account, const std::string &token);
std::string forAccount(std::int64_t account); // Trader, AssetList, SymbolsList, Reconcile, Pnl
std::string symbolsById(std::int64_t account, const std::vector<std::int64_t> &ids);
std::string trendbars(std::int64_t account, std::int64_t symbolId, int period, std::int64_t fromMs,
                      std::int64_t toMs, int count);
std::string dealList(std::int64_t account, std::int64_t fromMs, std::int64_t toMs, int maxRows);
struct OrderSpec {
  std::int64_t symbolId = 0;
  int type = 1;              // MARKET 1, LIMIT 2, STOP 3
  int side = 1;              // BUY 1, SELL 2
  std::int64_t volume = 0;   // 0.01 of a unit
  std::string limitPrice, stopPrice, stopLoss, takeProfit; // decimal text, pending orders
  std::int64_t relativeStopLoss = 0, relativeTakeProfit = 0; // 1/100000, market orders
  bool trailing = false;
  std::int64_t expiryMs = 0;
  std::string label, clientOrderId;
};
std::string newOrder(std::int64_t account, const OrderSpec &o);
std::string closePosition(std::int64_t account, std::int64_t position, std::int64_t volume);
// Empty text leaves that level unset (cTrader removes it).
std::string amendPosition(std::int64_t account, std::int64_t position, const std::string &sl,
                          const std::string &tp);
std::string cancelOrder(std::int64_t account, std::int64_t order);

// Conversions.
std::int64_t fromRaw(std::int64_t raw, int digits); // 1/100000 -> points
std::int64_t toRaw(std::int64_t points, int digits); // points -> 1/100000
// A price in points as decimal text with at most `brokerDigits` decimals.
std::string priceText(std::int64_t points, int digits, int brokerDigits);
std::int64_t cents(std::int64_t money, int moneyDigits); // money -> 1/100 of the currency
// A double price as JSON text ("1.10455") -> points.
std::optional<std::int64_t> pricePoints(const json::Value &v, int digits);
// Period numbers for our nine chart frames, and their length in minutes.
int periodOf(int frame);
std::int64_t frameMinutes(int frame);
// Bars from a trendbar list (low + deltas), oldest first, last one marked
// incomplete when it has not closed by nowMs.
std::vector<oanda::Candle> bars(const json::Value &trendbars, int digits, int frame, std::int64_t nowMs);
// Error codes that mean the credentials themselves are wrong or revoked.
bool refusal(const std::string &errorCode);
} // namespace vt::ctrader
