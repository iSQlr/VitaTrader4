#include "ctbroker.hpp"
#include "ctrader.hpp"
#include <algorithm>
#include <atomic>
#include <map>
#include <pthread.h>
#include <unistd.h>
namespace vt {
using namespace ctrader;
using json::Value;
namespace {
constexpr int N = oanda::instrumentCount;
// Names brokers give our instruments; the first one the account offers wins.
const std::vector<std::string> aliases[N] = {
    {"EURUSD"}, {"GBPUSD"}, {"AUDUSD"}, {"USDCAD"}, {"USDCHF"}, {"EURGBP"},
    {"USDJPY"}, {"NZDUSD"}, {"EURJPY"}, {"GBPJPY"}, {"XAUUSD", "GOLD"},
    {"USTEC", "NAS100", "US100", "NAS100.cash", "USTECH", "NDX100"}};
std::int64_t i64(const Value &v) { return v.integer().value_or(0); }
} // namespace

struct CtraderBroker::Impl {
  Factory factory;
  Clock clock;
  LinkUp linkUp;
  Reconnect reconnect;
  mutable std::mutex lock;
  // Wishes from the UI (under lock).
  bool wanted = false;
  std::uint64_t generation = 0;
  Login login;
  int watchSymbol = -1, watchFrame = -1;
  Command command;
  bool historyWanted = false;
  int eaWanted = -1, historyFor = -1;
  View view;
  // Worker state.
  std::uint64_t workerGeneration = 0;
  Login creds;
  std::unique_ptr<Socket> sock;
  enum Phase { Idle, AppAuth, Accounts, AccountAuth, Setup, Ready } phase = Idle;
  std::uint64_t phaseAt = 0, lastSend = 0, lastBeat = 0;
  std::int64_t account = 0, login64 = 0;
  std::string brokerName;
  int moneyDigits = 2;
  std::int64_t depositAsset = 0, balance = 0; // balance in cents
  std::string currency = "USD";
  std::int64_t symbolId[N]{}, lotSize[N]{}, minVolume[N]{}, stepVolume[N]{};
  int brokerDigits[N]{};
  std::int64_t bidRaw[N]{}, askRaw[N]{};
  std::map<std::int64_t, int> symbolIndex;
  struct Position {
    oanda::Trade t;
    std::int64_t volume = 0, usedMargin = 0; // 0.01 units; cents
  };
  std::vector<Position> positions;
  std::vector<oanda::Pending> pending;
  std::vector<std::string> pendingIds; // their clientOrderId, same order
  std::map<std::int64_t, std::int64_t> pnl; // position -> cents
  std::uint64_t nextReconcile = 0, nextCandles = 0, nextEa = 0, lastHistorical = 0;
  int haveSymbol = -1, haveFrame = -1, haveEa = -1;
  enum What { None, Chart, Ea, History, Deals, Lookup, Cmd };
  struct Want {
    What what;
    int symbol, frame;
  };
  std::map<std::string, Want> waiting; // clientMsgId -> purpose
  unsigned msgCount = 0;
  int chartShrink = 0, historyShrink = 0;
  // The command in flight.
  bool inflight = false, lookingUp = false;
  Command cmd;
  std::string cmdMsg, cid;
  std::uint64_t cmdAt = 0;
  std::int64_t cmdPosition = 0, cmdOrder = 0;
  // Thread.
  pthread_t thread{};
  std::atomic<bool> running{false};
  bool started = false;

  Impl(Factory f, Clock c, LinkUp l, Reconnect::Random r)
      : factory(std::move(f)), clock(std::move(c)), linkUp(std::move(l)), reconnect(r) {}
  // Changes the view unless the user signed in again or out meanwhile.
  void publish(const std::function<void(View &)> &change) {
    std::lock_guard<std::mutex> g(lock);
    if (generation != workerGeneration)
      return;
    change(view);
    view.seq++;
  }
  std::string send(int type, const std::string &payload, Want p = {None, -1, -1}, std::uint64_t now = 0) {
    if (!sock)
      return "";
    std::string id = type == Heartbeat ? "" : "m" + std::to_string(++msgCount);
    if (!id.empty() && p.what != None)
      waiting[id] = p;
    if (!sock->send(request(type, id, payload)))
      sock.reset(); // noticed by step()
    lastSend = now ? now : clock();
    return id;
  }
  void finish(bool ok, const std::string &text) {
    inflight = lookingUp = false;
    cmd = Command{};
    std::lock_guard<std::mutex> g(lock);
    if (generation != workerGeneration)
      return;
    command = Command{};
    view.busy = false;
    view.result = text;
    view.resultOk = ok;
    view.resultSeq++;
    view.seq++;
  }
  void lost(std::uint64_t now, const std::string &why) {
    bool wasReady = phase == Ready;
    sock.reset();
    phase = Idle;
    waiting.clear();
    haveSymbol = haveFrame = haveEa = -1;
    if (inflight)
      finish(false, why + ": outcome unknown. Check positions before trying again.");
    if (wasReady)
      reconnect.dropped(now);
    else
      reconnect.attemptFailed(now);
    publish([&](View &v) {
      v.state = State::Retrying;
      v.message = why;
      v.historyLoading = false;
    });
  }
  void refuse(const std::string &why) {
    reconnect.rejected();
    sock.reset();
    phase = Idle;
    waiting.clear();
    if (inflight)
      finish(false, why);
    {
      std::lock_guard<std::mutex> g(lock);
      wanted = false;
    }
    publish([&](View &v) {
      v.state = State::Refused;
      v.message = why;
    });
  }
  int indexOf(std::int64_t id) const {
    auto it = symbolIndex.find(id);
    return it == symbolIndex.end() ? -1 : it->second;
  }
  int digits(int i) const { return oanda::digitsOf(i); }
  std::string price(int i, std::int64_t points) const {
    return points > 0 ? priceText(points, digits(i), brokerDigits[i] ? brokerDigits[i] : digits(i)) : "";
  }
  void publishAccount() {
    std::int64_t open = 0, used = 0;
    std::vector<oanda::Trade> trades;
    for (auto &p : positions) {
      auto t = p.t;
      auto it = pnl.find(std::stoll(t.id));
      t.unrealized = it == pnl.end() ? 0 : it->second;
      open += t.unrealized;
      used += p.usedMargin;
      trades.push_back(t);
    }
    publish([&](View &v) {
      v.account.id = std::to_string(login64);
      v.account.currency = currency;
      v.account.balance = balance;
      v.account.nav = balance + open;
      v.account.unrealized = open;
      v.account.marginUsed = used;
      v.account.marginAvailable = balance + open - used;
      v.account.openTrades = int(trades.size());
      v.account.pendingOrders = int(pending.size());
      v.trades = std::move(trades);
      v.pending = pending;
    });
  }
  void reconcile(const Value &p) {
    positions.clear();
    pending.clear();
    pendingIds.clear();
    for (auto &x : p["position"].items) {
      const Value &td = x["tradeData"];
      int i = indexOf(i64(td["symbolId"]));
      Position pos;
      pos.volume = i64(td["volume"]);
      int md = x.has("moneyDigits") ? int(i64(x["moneyDigits"])) : moneyDigits;
      pos.usedMargin = cents(i64(x["usedMargin"]), md);
      auto &t = pos.t;
      t.id = std::to_string(i64(x["positionId"]));
      t.symbol = i;
      t.instrument = i >= 0 ? aliases[i][0] : "";
      t.units = pos.volume / 100 * (i64(td["tradeSide"]) == 2 ? -1 : 1);
      if (i >= 0) {
        t.price = pricePoints(x["price"], digits(i)).value_or(0);
        t.sl = pricePoints(x["stopLoss"], digits(i)).value_or(0);
        t.tp = pricePoints(x["takeProfit"], digits(i)).value_or(0);
      }
      t.openTime = i64(td["openTimestamp"]) / 1000;
      t.clientId = td["label"].str();
      positions.push_back(pos);
    }
    for (auto &o : p["order"].items) {
      std::int64_t type = i64(o["orderType"]);
      if ((type != 2 && type != 3) || o["closingOrder"].boolean)
        continue; // market orders in flight, and stop loss / take profit orders
      const Value &td = o["tradeData"];
      int i = indexOf(i64(td["symbolId"]));
      if (i < 0)
        continue;
      oanda::Pending q;
      q.id = std::to_string(i64(o["orderId"]));
      q.type = type == 2 ? "LIMIT" : "STOP";
      q.symbol = i;
      q.instrument = aliases[i][0];
      q.units = i64(td["volume"]) / 100 * (i64(td["tradeSide"]) == 2 ? -1 : 1);
      q.price = pricePoints(type == 2 ? o["limitPrice"] : o["stopPrice"], digits(i)).value_or(0);
      q.sl = pricePoints(o["stopLoss"], digits(i)).value_or(0);
      q.tp = pricePoints(o["takeProfit"], digits(i)).value_or(0);
      pending.push_back(q);
      pendingIds.push_back(o["clientOrderId"].str());
    }
    publishAccount();
  }
  // A late reply settles a command that timed out; nothing is resent.
  void settleByLookup() {
    switch (cmd.kind) {
    case Command::Order:
      for (auto &p : positions)
        if (p.t.clientId == cid)
          return finish(true, "Filled (found by its ID after a slow reply), position " + p.t.id);
      for (std::size_t k = 0; k < pending.size(); k++)
        if (pendingIds[k] == cid)
          return finish(true, "Order " + pending[k].id + " is pending (found by its ID after a slow reply)");
      return finish(false, "No reply within 20 s and nothing open with ID " + cid +
                               ". Check History before trying again.");
    case Command::Close:
      for (auto &p : positions)
        if (p.t.id == std::to_string(cmdPosition))
          return finish(false, "No reply: position " + p.t.id + " is still open.");
      return finish(true, "Closed (confirmed after a slow reply)");
    case Command::Cancel:
      for (auto &q : pending)
        if (q.id == std::to_string(cmdOrder))
          return finish(false, "No reply: order " + q.id + " is still pending.");
      return finish(true, "Cancelled (confirmed after a slow reply)");
    default:
      return finish(false, "No reply: check the position's levels.");
    }
  }
  void handle(const Message &m, std::uint64_t now) {
    Want why{None, -1, -1};
    if (!m.id.empty()) {
      auto it = waiting.find(m.id);
      if (it != waiting.end())
        why = it->second, waiting.erase(it);
    }
    const Value &p = m.payload;
    switch (m.type) {
    case Heartbeat:
      return;
    case AppAuthRes:
      phase = Accounts, phaseAt = now;
      send(AccountsReq, accounts(creds.token.reveal()), {}, now);
      return;
    case AccountsRes: {
      std::string want = creds.account;
      for (auto &a : p["ctidTraderAccount"].items) {
        bool live = a["isLive"].boolean;
        std::string number = std::to_string(i64(a["traderLogin"]));
        if (live != creds.live || (!want.empty() && number != want))
          continue;
        account = i64(a["ctidTraderAccountId"]);
        login64 = i64(a["traderLogin"]);
        brokerName = a["brokerTitleShort"].str();
        break;
      }
      if (!account)
        return refuse(want.empty() ? std::string("This token has no ") + (creds.live ? "live" : "demo") +
                                         " cTrader accounts"
                                   : "Account " + want.substr(0, 20) + " is not on this token (" +
                                         (creds.live ? "live" : "demo") + ")");
      phase = AccountAuth, phaseAt = now;
      send(AccountAuthReq, accountAuth(account, creds.token.reveal()), {}, now);
      return;
    }
    case AccountAuthRes:
      phase = Setup, phaseAt = now;
      send(TraderReq, forAccount(account), {}, now);
      send(AssetListReq, forAccount(account), {}, now);
      send(SymbolsListReq, forAccount(account), {}, now);
      return;
    case TraderRes:
    case TraderUpdate: {
      const Value &t = p["trader"];
      moneyDigits = t.has("moneyDigits") ? int(i64(t["moneyDigits"])) : 2;
      balance = cents(i64(t["balance"]), moneyDigits);
      depositAsset = i64(t["depositAssetId"]);
      if (!brokerName.size())
        brokerName = t["brokerName"].str();
      if (phase == Ready)
        publishAccount();
      return;
    }
    case AssetListRes:
      for (auto &a : p["asset"].items)
        if (i64(a["assetId"]) == depositAsset) {
          currency = a["displayName"].str().empty() ? a["name"].str() : a["displayName"].str();
          if (currency.size() > 8)
            currency.resize(8);
        }
      return;
    case SymbolsListRes: {
      std::vector<std::int64_t> ids;
      for (int i = 0; i < N; i++)
        for (auto &name : aliases[i]) {
          bool found = false;
          for (auto &s : p["symbol"].items)
            if (s["symbolName"].str() == name && (!s.has("enabled") || s["enabled"].boolean)) {
              symbolId[i] = i64(s["symbolId"]);
              symbolIndex[symbolId[i]] = i;
              ids.push_back(symbolId[i]);
              found = true;
              break;
            }
          if (found)
            break;
        }
      if (ids.empty())
        return refuse("None of VitaTrader4's instruments are on this account");
      send(SymbolByIdReq, symbolsById(account, ids), {}, now);
      return;
    }
    case SymbolByIdRes: {
      std::vector<std::int64_t> ids;
      for (auto &s : p["symbol"].items) {
        int i = indexOf(i64(s["symbolId"]));
        if (i < 0)
          continue;
        brokerDigits[i] = int(i64(s["digits"]));
        lotSize[i] = i64(s["lotSize"]);
        minVolume[i] = i64(s["minVolume"]);
        stepVolume[i] = i64(s["stepVolume"]);
        ids.push_back(symbolId[i]);
      }
      send(SubscribeSpotsReq, symbolsById(account, ids), {}, now);
      send(ReconcileReq, forAccount(account), {}, now);
      send(PnlReq, forAccount(account), {}, now);
      phase = Ready;
      reconnect.connectedAt(now);
      nextReconcile = now + reconcileMs;
      nextCandles = nextEa = now;
      std::string venue = (brokerName.empty() ? "" : brokerName + " ") + "cTrader " +
                          (creds.live ? "live" : "demo");
      publish([&](View &v) {
        v.state = State::Online;
        v.live = creds.live;
        v.venue = venue;
        v.message = "Signed in to " + std::to_string(login64);
      });
      {
        std::lock_guard<std::mutex> g(lock);
        historyWanted = true;
      }
      publishAccount();
      return;
    }
    case Spot: {
      int i = indexOf(i64(p["symbolId"]));
      if (i < 0)
        return;
      if (p.has("bid"))
        bidRaw[i] = i64(p["bid"]);
      if (p.has("ask"))
        askRaw[i] = i64(p["ask"]);
      if (!bidRaw[i] || !askRaw[i])
        return;
      std::int64_t t = p.has("timestamp") ? i64(p["timestamp"]) / 1000 : std::int64_t(now / 1000);
      oanda::Quote q;
      q.symbol = i;
      q.bid = fromRaw(bidRaw[i], digits(i));
      q.ask = fromRaw(askRaw[i], digits(i));
      q.tradeable = true;
      q.time = t;
      publish([&](View &v) {
        v.quotes[i] = q;
        v.quoteMs = now;
      });
      return;
    }
    case ReconcileRes:
      reconcile(p);
      if (why.what == Lookup && inflight)
        settleByLookup();
      return;
    case PnlRes: {
      int md = p.has("moneyDigits") ? int(i64(p["moneyDigits"])) : moneyDigits;
      pnl.clear();
      for (auto &x : p["positionUnrealizedPnL"].items)
        pnl[i64(x["positionId"])] = cents(i64(x["netUnrealizedPnL"]), md);
      publishAccount();
      return;
    }
    case TrendbarsRes: {
      if (why.symbol < 0)
        return;
      auto list = bars(p["trendbar"], digits(why.symbol), why.frame, std::int64_t(now));
      if (why.what == Chart)
        publish([&](View &v) {
          v.candleSymbol = why.symbol, v.candleFrame = why.frame;
          v.candles = std::move(list);
        });
      else if (why.what == Ea)
        publish([&](View &v) {
          v.eaSymbol = why.symbol;
          v.eaCandles = std::move(list);
        });
      else if (why.what == History)
        publish([&](View &v) {
          v.historySymbol = why.symbol;
          v.history = std::move(list);
          v.historyLoading = false;
        });
      return;
    }
    case DealListRes: {
      std::vector<oanda::Trade> closed;
      for (auto &x : p["deal"].items) {
        const Value &c = x["closePositionDetail"];
        if (c.type != Value::Object)
          continue; // opening deals
        int i = indexOf(i64(x["symbolId"]));
        oanda::Trade t;
        t.id = std::to_string(i64(x["positionId"]));
        t.symbol = i;
        t.instrument = i >= 0 ? aliases[i][0] : "";
        // The closing deal trades the opposite side of the position.
        t.units = i64(x["filledVolume"]) / 100 * (i64(x["tradeSide"]) == 2 ? 1 : -1);
        if (i >= 0) {
          t.price = pricePoints(c["entryPrice"], digits(i)).value_or(0);
          t.closePrice = pricePoints(x["executionPrice"], digits(i)).value_or(0);
        }
        int md = c.has("moneyDigits") ? int(i64(c["moneyDigits"])) : moneyDigits;
        t.realized = cents(i64(c["grossProfit"]) + i64(c["swap"]) + i64(c["commission"]), md);
        t.closeTime = i64(x["executionTimestamp"]) / 1000;
        closed.push_back(t);
      }
      std::sort(closed.begin(), closed.end(), [](auto &a, auto &b) { return a.closeTime > b.closeTime; });
      publish([&](View &v) { v.closed = std::move(closed); });
      return;
    }
    case Execution: {
      nextReconcile = now; // refresh positions straight away
      if (!inflight)
        return;
      const Value &o = p["order"], &pos = p["position"];
      int type = int(i64(p["executionType"]));
      bool match = (!m.id.empty() && m.id == cmdMsg) || (!cid.empty() && o["clientOrderId"].str() == cid) ||
                   (cmdPosition && i64(pos["positionId"]) == cmdPosition) ||
                   (cmdOrder && i64(o["orderId"]) == cmdOrder);
      if (!match)
        return;
      std::string code = p["errorCode"].str();
      if (type == Rejected || type == CancelRejected)
        return finish(false, "Rejected" + (code.empty() ? std::string() : ": " + code));
      switch (cmd.kind) {
      case Command::Order: {
        std::int64_t ot = i64(o["orderType"]);
        if (type == Filled || type == PartialFill) {
          int i = cmd.order.symbol;
          auto at = pricePoints(o["executionPrice"], digits(i));
          return finish(true, "Filled" + (at ? " at " + json::decimal(*at, digits(i)) : std::string()) +
                                  ", position " + std::to_string(i64(pos["positionId"])));
        }
        if (type == Accepted && (ot == 2 || ot == 3))
          return finish(true, "Order " + std::to_string(i64(o["orderId"])) + " is pending");
        if (type == Cancelled || type == Expired)
          return finish(false, "cTrader cancelled the order" + (code.empty() ? std::string() : ": " + code));
        return; // accepted market order: the fill follows
      }
      case Command::Close:
        if (type == Filled || type == PartialFill)
          return finish(true, "Closed position " + std::to_string(cmdPosition));
        return;
      case Command::Modify:
        return finish(true, "Levels saved on position " + std::to_string(cmdPosition));
      case Command::Cancel:
        if (type == Cancelled)
          return finish(true, "Cancelled order " + std::to_string(cmdOrder));
        return;
      default:
        return;
      }
    }
    case OrderError:
      if (inflight)
        finish(false, p["description"].str().empty() ? p["errorCode"].str() : p["description"].str());
      return;
    case Error:
    case ErrorCommon: {
      std::string code = p["errorCode"].str(), text = p["description"].str();
      std::string say = text.empty() ? code : text;
      if (inflight && !m.id.empty() && m.id == cmdMsg)
        return finish(false, say);
      if (phase != Ready || refusal(code))
        return refusal(code) ? refuse("cTrader refused the sign-in: " + say) : lost(now, "cTrader: " + say);
      if (why.what == Chart)
        chartShrink = std::min(chartShrink + 1, 4), haveSymbol = -1;
      else if (why.what == History) {
        if (historyShrink < 3) {
          historyShrink++;
          std::lock_guard<std::mutex> g(lock);
          historyFor = why.symbol; // ask again for a shorter window
        } else
          publish([&](View &v) {
            v.historyLoading = false;
            v.message = "History: " + say;
          });
      } else if (why.what == Deals) {
        std::lock_guard<std::mutex> g(lock);
        historyWanted = false;
      } else
        publish([&](View &v) { v.message = say; });
      return;
    }
    case TokenInvalidated:
      return refuse("cTrader access token was revoked or refreshed: get a new one");
    case ClientDisconnect:
      return lost(now, "cTrader closed the connection: " + p["reason"].str());
    default:
      return;
    }
  }
  // Sends the queued command once.
  void sendCommand(std::uint64_t now) {
    Command c;
    {
      std::lock_guard<std::mutex> g(lock);
      c = command;
    }
    if (c.kind == Command::None)
      return;
    cmd = c;
    cid.clear();
    cmdPosition = cmdOrder = 0;
    inflight = true, lookingUp = false;
    cmdAt = now;
    auto fail = [&](const std::string &why) { finish(false, why); };
    switch (c.kind) {
    case Command::Order: {
      auto &o = c.order;
      int i = o.symbol;
      if (i < 0 || i >= N || !symbolId[i])
        return fail("This instrument isn't offered on this account");
      std::int64_t volume = std::int64_t(o.size) * lotSize[i] / 100;
      if (volume <= 0 || volume < minVolume[i])
        return fail("Volume is below this broker's minimum of " +
                    json::decimal(lotSize[i] ? minVolume[i] * 100 / lotSize[i] : 0, 2) + " lots");
      if (stepVolume[i] > 0)
        volume -= volume % stepVolume[i];
      int dir = o.units > 0 ? 1 : o.units < 0 ? -1 : 0;
      if (!dir)
        return fail("Order has no direction");
      OrderSpec s;
      s.symbolId = symbolId[i];
      s.side = dir > 0 ? 1 : 2;
      s.volume = volume;
      s.type = o.type == oanda::NewOrder::Market ? 1 : o.type == oanda::NewOrder::Limit ? 2 : 3;
      if (s.type == 1) {
        std::int64_t ref = fromRaw(dir > 0 ? askRaw[i] : bidRaw[i], digits(i));
        if (!ref)
          return fail("No price yet for this instrument");
        if (o.sl)
          s.relativeStopLoss = toRaw(std::max<std::int64_t>(1, std::llabs(ref - o.sl)), digits(i));
        if (o.tp)
          s.relativeTakeProfit = toRaw(std::max<std::int64_t>(1, std::llabs(o.tp - ref)), digits(i));
        if (o.trail && !o.sl)
          s.relativeStopLoss = toRaw(o.trail, digits(i));
      } else {
        (s.type == 2 ? s.limitPrice : s.stopPrice) = price(i, o.price);
        s.stopLoss = price(i, o.sl);
        s.takeProfit = price(i, o.tp);
        if (o.expiry > 0)
          s.expiryMs = o.expiry * 1000;
      }
      s.trailing = o.trail > 0 && (o.sl || s.type == 1);
      cid = o.clientId.empty() ? "vt4-" + std::to_string(now / 1000) + "-" + std::to_string(msgCount + 1)
                               : o.clientId;
      s.label = s.clientOrderId = cid;
      cmdMsg = send(NewOrderReq, newOrder(account, s), {Cmd, i, -1}, now);
      return;
    }
    case Command::Close: {
      cmdPosition = std::atoll(c.id.c_str());
      std::int64_t full = 0;
      int i = -1;
      for (auto &p : positions)
        if (p.t.id == c.id)
          full = p.volume, i = p.t.symbol;
      if (!full)
        return fail("Position " + c.id + " is not open");
      std::int64_t volume = full;
      if (c.order.size > 0 && i >= 0)
        volume = std::min(full, std::int64_t(c.order.size) * lotSize[i] / 100);
      cmdMsg = send(ClosePositionReq, closePosition(account, cmdPosition, volume), {Cmd, -1, -1}, now);
      return;
    }
    case Command::Modify: {
      cmdPosition = std::atoll(c.id.c_str());
      int i = c.order.symbol;
      cmdMsg = send(AmendPositionReq, amendPosition(account, cmdPosition, price(i, c.sl), price(i, c.tp)),
                    {Cmd, -1, -1}, now);
      return;
    }
    case Command::Cancel:
      cmdOrder = std::atoll(c.id.c_str());
      cmdMsg = send(CancelOrderReq, cancelOrder(account, cmdOrder), {Cmd, -1, -1}, now);
      return;
    default:
      return fail("Nothing to send");
    }
  }
  // Trendbar window: twice the bars wanted, halved after each refusal.
  void askBars(What what, int symbol, int frame, int count, int shrink, std::uint64_t now) {
    std::int64_t minutes = frameMinutes(frame) * count * 2;
    minutes = std::min<std::int64_t>(minutes, frame <= 3 ? 7 * 1440 : 400 * 1440);
    minutes >>= shrink;
    std::int64_t to = std::int64_t(now), from = to - std::max<std::int64_t>(minutes, 60) * 60000;
    send(TrendbarsReq, trendbars(account, symbolId[symbol], periodOf(frame), from, to, count),
         {what, symbol, frame}, now);
    lastHistorical = now;
  }
};

CtraderBroker::CtraderBroker(Factory f, Clock c, LinkUp l, Reconnect::Random r)
    : d(new Impl(std::move(f), std::move(c), std::move(l), r)) {}
CtraderBroker::~CtraderBroker() { stop(); }
void CtraderBroker::signIn(const Login &l) {
  std::lock_guard<std::mutex> g(d->lock);
  d->wanted = true;
  d->generation++;
  d->login = l;
  d->command = Command{};
  d->view = View{};
  d->view.state = State::Connecting;
  d->view.live = l.live;
  d->view.venue = std::string("cTrader ") + (l.live ? "live" : "demo");
  d->view.message = "Signing in to cTrader";
  d->view.seq++;
}
void CtraderBroker::signOut() {
  std::lock_guard<std::mutex> g(d->lock);
  d->wanted = false;
  d->generation++;
  d->login = Login{};
  d->command = Command{};
  std::uint64_t seq = d->view.seq + 1;
  d->view = View{};
  d->view.message = "Signed out";
  d->view.seq = seq;
}
void CtraderBroker::watch(int symbol, int frame) {
  std::lock_guard<std::mutex> g(d->lock);
  d->watchSymbol = symbol, d->watchFrame = frame;
}
void CtraderBroker::watchEa(int symbol) {
  std::lock_guard<std::mutex> g(d->lock);
  d->eaWanted = symbol;
}
void CtraderBroker::loadHistory(int symbol) {
  std::lock_guard<std::mutex> g(d->lock);
  d->historyFor = symbol;
  d->view.historyLoading = symbol >= 0;
  d->view.seq++;
}
void CtraderBroker::refreshHistory() {
  std::lock_guard<std::mutex> g(d->lock);
  d->historyWanted = true;
}
bool CtraderBroker::submit(const Command &c, std::string &why) {
  std::lock_guard<std::mutex> g(d->lock);
  if (d->view.state != State::Online)
    why = "Not signed in";
  else if (d->view.live)
    why = "Live trading is off in this build: use a demo account";
  else if (d->view.busy)
    why = "Still working on the last request";
  else if (c.kind == Command::None)
    why = "Nothing to send";
  else {
    d->command = c;
    d->view.busy = true;
    d->view.seq++;
    return true;
  }
  return false;
}
Broker::View CtraderBroker::view() const {
  std::lock_guard<std::mutex> g(d->lock);
  return d->view;
}
std::uint64_t CtraderBroker::seq() const {
  std::lock_guard<std::mutex> g(d->lock);
  return d->view.seq;
}

void CtraderBroker::step() {
  auto &s = *d;
  std::uint64_t now = s.clock();
  bool wanted, history;
  std::uint64_t generation;
  Login login;
  int symbol, frame, ea, historyFor;
  bool haveCommand;
  {
    std::lock_guard<std::mutex> g(s.lock);
    wanted = s.wanted;
    generation = s.generation;
    symbol = s.watchSymbol, frame = s.watchFrame;
    ea = s.eaWanted, historyFor = s.historyFor;
    history = s.historyWanted;
    haveCommand = s.command.kind != Command::None;
    if (generation != s.workerGeneration)
      login = s.login;
  }
  if (generation != s.workerGeneration) {
    s.workerGeneration = generation;
    s.sock.reset();
    s.phase = Impl::Idle;
    s.waiting.clear();
    s.inflight = s.lookingUp = false;
    s.positions.clear();
    s.pending.clear();
    s.pnl.clear();
    s.symbolIndex.clear();
    for (int i = 0; i < N; i++)
      s.symbolId[i] = s.bidRaw[i] = s.askRaw[i] = 0;
    s.account = s.login64 = 0;
    s.brokerName.clear();
    s.haveSymbol = s.haveFrame = s.haveEa = -1;
    s.reconnect.signOut();
    if (wanted) {
      s.reconnect.signIn(now);
      s.creds = login;
    }
  }
  if (!wanted) {
    s.sock.reset();
    s.phase = Impl::Idle;
    return;
  }
  if (!s.sock) {
    bool link = s.linkUp();
    if (!s.reconnect.shouldAttempt(now, link)) {
      if (!link)
        s.publish([](View &v) {
          if (v.state != State::Refused)
            v.message = "Waiting for Wi-Fi";
        });
      return;
    }
    s.publish([](View &v) {
      if (v.state != State::Connecting)
        v.state = State::Retrying;
      v.message = "Connecting to cTrader";
    });
    s.account = 0;
    s.sock = s.factory(s.creds.live);
    if (!s.sock) {
      s.reconnect.attemptFailed(now);
      s.publish([](View &v) {
        v.state = State::Retrying;
        v.message = "Can't reach cTrader";
      });
      return;
    }
    s.phase = Impl::AppAuth;
    s.phaseAt = s.lastBeat = now;
    s.send(AppAuthReq, appAuth(s.creds.clientId, s.creds.clientSecret.reveal()), {}, now);
    return;
  }
  for (int k = 0; k < 400 && s.sock; k++) {
    std::string text;
    auto r = s.sock->receive(text);
    if (r == Socket::Result::Waiting)
      break;
    if (r != Socket::Result::Message)
      return s.lost(now, "Connection to cTrader closed");
    if (auto m = parse(text))
      s.handle(*m, now);
  }
  if (!s.sock) { // a send failed; refusals have already set Idle
    if (s.phase != Impl::Idle)
      s.lost(now, "Connection to cTrader closed");
    return;
  }
  if (s.phase != Impl::Ready) {
    if (now - s.phaseAt > handshakeMs)
      s.lost(now, "cTrader did not answer in time");
    return;
  }
  // cTrader asks for a heartbeat every 10 s whatever else is sent.
  if (now - s.lastBeat >= heartbeatMs) {
    s.lastBeat = now;
    s.send(Heartbeat, "{}", {}, now);
  }
  // One command at a time; a slow one is looked up, never resent.
  if (!s.inflight && haveCommand)
    return s.sendCommand(now);
  if (s.inflight && !s.lookingUp && now - s.cmdAt > commandMs) {
    s.lookingUp = true;
    s.send(ReconcileReq, forAccount(s.account), {Impl::Lookup, -1, -1}, now);
    return;
  }
  if (s.inflight && s.lookingUp && now - s.cmdAt > 3 * commandMs)
    return s.finish(false, "No reply from cTrader: check positions before trying again");
  if (now >= s.nextReconcile) {
    s.nextReconcile = now + reconcileMs;
    s.send(ReconcileReq, forAccount(s.account), {}, now);
    s.send(PnlReq, forAccount(s.account), {}, now);
    s.send(TraderReq, forAccount(s.account), {}, now);
  }
  // Historical requests: at most four a second (cTrader allows five).
  if (now - s.lastHistorical < 250)
    return;
  if (symbol >= 0 && symbol < N && frame >= 0 && s.symbolId[symbol] &&
      (symbol != s.haveSymbol || frame != s.haveFrame || now >= s.nextCandles)) {
    if (symbol != s.haveSymbol || frame != s.haveFrame)
      s.chartShrink = 0;
    s.haveSymbol = symbol, s.haveFrame = frame;
    s.nextCandles = now + candleMs;
    return s.askBars(Impl::Chart, symbol, frame, candleCount, s.chartShrink, now);
  }
  if (ea >= 0 && ea < N && s.symbolId[ea] && (ea != s.haveEa || now >= s.nextEa)) {
    int count = ea != s.haveEa ? eaHistory : eaCount;
    s.haveEa = ea;
    s.nextEa = now + eaMs;
    return s.askBars(Impl::Ea, ea, 0, count, 0, now);
  }
  if (historyFor >= 0 && historyFor < N) {
    {
      std::lock_guard<std::mutex> g(s.lock);
      s.historyFor = -1;
    }
    if (!s.symbolId[historyFor]) {
      s.publish([](View &v) { v.historyLoading = false; });
      return;
    }
    return s.askBars(Impl::History, historyFor, 0, historyCount, s.historyShrink, now);
  }
  if (history) {
    {
      std::lock_guard<std::mutex> g(s.lock);
      s.historyWanted = false;
    }
    std::int64_t to = std::int64_t(now);
    s.send(DealListReq, dealList(s.account, to - 7LL * 86400000, to, 200), {Impl::Deals, -1, -1}, now);
    s.lastHistorical = now;
  }
}

void *CtraderBroker::run(void *self) {
  auto *b = static_cast<CtraderBroker *>(self);
  while (b->d->running.load()) {
    b->step();
    usleep(50 * 1000);
  }
  return nullptr;
}
bool CtraderBroker::start() {
  if (d->started)
    return true;
  d->running = true;
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 512 * 1024);
  d->started = pthread_create(&d->thread, &attr, run, this) == 0;
  pthread_attr_destroy(&attr);
  if (!d->started)
    d->running = false;
  return d->started;
}
void CtraderBroker::stop() {
  if (!d || !d->started)
    return;
  d->running = false;
  pthread_join(d->thread, nullptr);
  d->started = false;
  d->sock.reset();
}
} // namespace vt
