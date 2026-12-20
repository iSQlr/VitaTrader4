#pragma once
// OANDA v20 REST client (https://developer.oanda.com/rest-live-v20/).
// Requests are built and responses parsed here without any I/O; a Transport
// sends them. Prices are integers in 1e-5 (all supported symbols quote five
// decimals); money is in cents of the account currency.
//
// Orders are never resent. Each carries a client ID; when the outcome of a
// submission is unknown (timeout, dropped connection, 5xx) the caller looks
// the order up by that ID with lookup() before doing anything else.
#include "json.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
namespace vt::oanda {
enum class Env { Practice, Live };
const char *restHost(Env e);
// Instruments: our symbol index <-> OANDA name ("EURUSD" <-> "EUR_USD").
std::string instrumentOf(int symbol);
int symbolOf(const std::string &instrument); // -1 if not one of ours
// Candle granularity for our 9 chart periods (M1 ... MN).
const char *granularityOf(int frame);
// Prices are integers in each symbol's points: 10^-digitsOf(symbol).
int digitsOf(int symbol);
constexpr int instrumentCount = 12;

struct Request {
  std::string method, path, body;
};
struct Response {
  long status = 0;
  std::string body;
  std::string transportError; // non-empty when no HTTP response arrived
};
struct Transport {
  virtual ~Transport() = default;
  virtual Response send(const Request &r) = 0;
};

struct Account {
  std::string id, currency, alias;
  std::int64_t balance = 0, nav = 0, unrealized = 0, marginUsed = 0,
               marginAvailable = 0; // cents
  int openTrades = 0, pendingOrders = 0;
  std::string lastTransactionID;
  bool hedging = false;
};
struct Quote {
  int symbol = -1;
  std::int64_t bid = 0, ask = 0;
  bool tradeable = false;
  std::int64_t time = 0; // unix seconds
};
struct Candle {
  std::int64_t time = 0;
  std::int64_t o = 0, h = 0, l = 0, c = 0;
  bool complete = false;
};
struct Trade {
  std::string id, instrument, clientId;
  int symbol = -1;
  std::int64_t units = 0; // signed: negative is short
  std::int64_t price = 0, sl = 0, tp = 0, trail = 0;
  std::int64_t unrealized = 0, realized = 0; // cents
  std::int64_t openTime = 0, closeTime = 0, closePrice = 0;
};
struct Pending {
  std::string id, instrument, type; // LIMIT, STOP, MARKET_IF_TOUCHED
  int symbol = -1;
  std::int64_t units = 0, price = 0, sl = 0, tp = 0;
};
struct NewOrder {
  enum Type { Market, Limit, Stop } type = Market;
  int symbol = 0;
  std::int64_t units = 0;      // signed, non-zero (OANDA)
  int size = 0;                // hundredths of a lot, unsigned (cTrader uses the broker's lot size)
  std::int64_t price = 0;      // Limit and Stop only
  std::int64_t sl = 0, tp = 0; // absolute prices, 0 = none
  std::int64_t trail = 0;      // trailing distance in points, 0 = none
  std::int64_t expiry = 0;     // unix seconds for GTD, 0 = good till cancelled
  std::string clientId;
};
enum class Outcome { Filled, Pending, Cancelled, Rejected, NotFound, Unknown };
struct OrderResult {
  Outcome outcome = Outcome::Unknown;
  std::string orderId, tradeId, message;
  std::int64_t price = 0;
};

// ---- requests
Request listAccounts();
Request summary(const std::string &account);
Request pricing(const std::string &account, const std::vector<int> &symbols);
Request candles(const std::string &account, int symbol, int frame, int count);
Request openTrades(const std::string &account);
Request pendingOrders(const std::string &account);
Request closedTrades(const std::string &account, int count);
Request createOrder(const std::string &account, const NewOrder &o);
Request lookup(const std::string &account, const std::string &clientId);
Request closeTrade(const std::string &account, const std::string &trade,
                   std::int64_t units); // 0 = all
Request setTradeLevels(const std::string &account, const std::string &trade,
                       std::int64_t sl, std::int64_t tp, int symbol = 0); // 0 removes
Request cancelOrder(const std::string &account, const std::string &order);

// ---- responses (nullopt when the body is not what OANDA documents)
std::optional<std::vector<std::string>> parseAccounts(const std::string &body);
std::optional<Account> parseSummary(const std::string &body);
std::optional<std::vector<Quote>> parsePricing(const std::string &body);
std::optional<std::vector<Candle>> parseCandles(const std::string &body, int symbol = 0);
std::optional<std::vector<Trade>> parseTrades(const std::string &body);
std::optional<std::vector<Pending>> parsePending(const std::string &body);
OrderResult parseOrder(const Response &r, int symbol = 0);
OrderResult parseLookup(const Response &r);
// A short, user-facing reason for a failed response.
std::string describe(const Response &r);
// Whether a failure leaves the outcome of a write unknown.
bool ambiguous(const Response &r);
// A new client order ID: "vt4-<seconds>-<counter>".
std::string newClientId(std::int64_t nowSeconds);

// ---- synchronous operations over a transport
template <class T> struct Result {
  std::optional<T> value;
  std::string error;
  long status = 0;        // HTTP status of the failed response
  bool network = false;   // no HTTP response: connection lost or timed out
  bool refused = false;   // token or account refused: retrying cannot help
  explicit operator bool() const { return value.has_value(); }
};
// Checks the token, picks `preferred` (or the only/first account) and loads
// its summary.
Result<Account> login(Transport &t, const std::string &preferred);
Result<Account> getSummary(Transport &t, const std::string &account);
Result<std::vector<Quote>> getPricing(Transport &t, const std::string &account,
                                      const std::vector<int> &symbols);
Result<std::vector<Candle>> getCandles(Transport &t, const std::string &account,
                                       int symbol, int frame, int count);
Result<std::vector<Trade>> getOpenTrades(Transport &t, const std::string &account);
Result<std::vector<Pending>> getPending(Transport &t, const std::string &account);
Result<std::vector<Trade>> getClosed(Transport &t, const std::string &account,
                                     int count);
// Submits once. If the outcome is unknown, looks it up once by client ID and
// reports that; it never resubmits.
OrderResult placeOrder(Transport &t, const std::string &account, NewOrder o,
                       std::int64_t nowSeconds);
Result<bool> closeTradeUnits(Transport &t, const std::string &account,
                             const std::string &trade, std::int64_t units);
Result<bool> modifyTrade(Transport &t, const std::string &account,
                         const std::string &trade, std::int64_t sl,
                         std::int64_t tp, int symbol = 0);
Result<bool> cancel(Transport &t, const std::string &account,
                    const std::string &order);
} // namespace vt::oanda
