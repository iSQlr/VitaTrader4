#include "broker.hpp"
#include <atomic>
#include <pthread.h>
#include <unistd.h>
namespace vt {
using namespace oanda;
struct OandaBroker::Impl {
  Factory factory;
  Clock clock;
  LinkUp linkUp;
  Reconnect reconnect;
  mutable std::mutex lock;
  // Wishes from the UI (under lock).
  bool wanted = false;
  std::uint64_t generation = 0; // bumps on every sign-in / sign-out
  Env env = Env::Practice;
  Secret token;
  std::string preferred;
  int watchSymbol = -1, watchFrame = -1;
  Command command;
  bool historyWanted = false;
  int eaWanted = -1, historyFor = -1;
  View view;
  // Worker state (worker only).
  std::unique_ptr<Transport> transport;
  std::uint64_t workerGeneration = 0;
  bool online = false;
  std::string accountId;
  std::uint64_t nextPrice = 0, nextAccount = 0, nextCandles = 0, nextEa = 0;
  int haveEa = -1;
  int haveSymbol = -1, haveFrame = -1;
  // Thread.
  pthread_t thread{};
  std::atomic<bool> running{false};
  bool started = false;

  Impl(Factory f, Clock c, LinkUp l, Reconnect::Random r)
      : factory(std::move(f)), clock(std::move(c)), linkUp(std::move(l)),
        reconnect(r) {}
  void publish(const std::function<void(View &)> &change) {
    std::lock_guard<std::mutex> g(lock);
    change(view);
    view.seq++;
  }
  void goOffline(State s, const std::string &why) {
    transport.reset();
    online = false;
    haveSymbol = haveFrame = -1;
    publish([&](View &v) {
      v.state = s;
      v.message = why;
    });
  }
  // A failed poll: lost connection, refused token, or a one-off error.
  template <class T> bool handle(const Result<T> &r, std::uint64_t now) {
    if (r)
      return true;
    if (r.refused) {
      reconnect.rejected();
      {
        std::lock_guard<std::mutex> g(lock);
        wanted = false;
      }
      goOffline(State::Refused, r.error);
    } else if (r.network || r.status >= 500 || r.status == 429) {
      reconnect.dropped(now);
      goOffline(State::Retrying, r.error);
    } else
      publish([&](View &v) { v.message = r.error; });
    return false;
  }
  std::string runCommand(const Command &c, bool &ok, std::uint64_t now) {
    ok = false;
    switch (c.kind) {
    case Command::Order: {
      OrderResult r = placeOrder(*transport, accountId, c.order, now / 1000);
      ok = r.outcome == Outcome::Filled || r.outcome == Outcome::Pending;
      switch (r.outcome) {
      case Outcome::Filled:
        return "Filled" + (r.price ? " at " + json::decimal(r.price, digitsOf(c.order.symbol)) : "") +
               (r.tradeId.empty() ? "" : ", trade " + r.tradeId);
      case Outcome::Pending:
        return "Order " + r.orderId + " is pending";
      case Outcome::Cancelled:
        return "OANDA cancelled the order" +
               (r.message.empty() ? "" : ": " + r.message);
      case Outcome::Rejected:
        return r.message.empty() ? "Rejected" : r.message;
      case Outcome::NotFound:
        return r.message;
      default:
        return r.message.empty() ? "Outcome unknown: check open trades" : r.message;
      }
    }
    case Command::Close: {
      auto r = closeTradeUnits(*transport, accountId, c.id, c.units);
      ok = bool(r);
      return ok ? "Closed trade " + c.id : r.error;
    }
    case Command::Modify: {
      auto r = modifyTrade(*transport, accountId, c.id, c.sl, c.tp, c.order.symbol);
      ok = bool(r);
      return ok ? "Levels saved on trade " + c.id : r.error;
    }
    case Command::Cancel: {
      auto r = cancel(*transport, accountId, c.id);
      ok = bool(r);
      return ok ? "Cancelled order " + c.id : r.error;
    }
    default:
      return "";
    }
  }
};

const char *stateName(Broker::State s) {
  switch (s) {
  case Broker::State::Connecting: return "Signing in";
  case Broker::State::Online: return "Online";
  case Broker::State::Retrying: return "Reconnecting";
  case Broker::State::Refused: return "Refused";
  default: return "Signed out";
  }
}

OandaBroker::OandaBroker(Factory f, Clock c, LinkUp l, Reconnect::Random r)
    : d(new Impl(std::move(f), std::move(c), std::move(l), r)) {}
OandaBroker::~OandaBroker() { stop(); }

void OandaBroker::signIn(Env env, const Secret &token, const std::string &account) {
  std::lock_guard<std::mutex> g(d->lock);
  d->wanted = true;
  d->generation++;
  d->env = env;
  d->token = token;
  d->preferred = account;
  d->command = Command{};
  d->view = View{};
  d->view.state = State::Connecting;
  d->view.live = env == Env::Live;
  d->view.venue = env == Env::Live ? "OANDA fxTrade" : "OANDA fxPractice";
  d->view.message = "Signing in to OANDA";
  d->view.seq++;
}
void OandaBroker::signIn(const Login &l) {
  signIn(l.live ? Env::Live : Env::Practice, l.token, l.account);
}
void OandaBroker::signOut() {
  std::lock_guard<std::mutex> g(d->lock);
  d->wanted = false;
  d->generation++;
  d->token = Secret();
  d->command = Command{};
  std::uint64_t seq = d->view.seq + 1;
  d->view = View{};
  d->view.message = "Signed out";
  d->view.seq = seq;
}
void OandaBroker::watch(int symbol, int frame) {
  std::lock_guard<std::mutex> g(d->lock);
  d->watchSymbol = symbol;
  d->watchFrame = frame;
}
void OandaBroker::watchEa(int symbol) {
  std::lock_guard<std::mutex> g(d->lock);
  d->eaWanted = symbol;
}
void OandaBroker::loadHistory(int symbol) {
  std::lock_guard<std::mutex> g(d->lock);
  d->historyFor = symbol;
  d->view.historyLoading = symbol >= 0;
  d->view.seq++;
}
void OandaBroker::refreshHistory() {
  std::lock_guard<std::mutex> g(d->lock);
  d->historyWanted = true;
}
bool OandaBroker::submit(const Command &c, std::string &why) {
  std::lock_guard<std::mutex> g(d->lock);
  if (d->view.state != State::Online)
    why = "Not signed in to OANDA";
  else if (d->env == Env::Live)
    why = "Live trading is off in this build: use an fxPractice account";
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
Broker::View OandaBroker::view() const {
  std::lock_guard<std::mutex> g(d->lock);
  return d->view;
}
std::uint64_t OandaBroker::seq() const {
  std::lock_guard<std::mutex> g(d->lock);
  return d->view.seq;
}

void OandaBroker::step() {
  std::uint64_t now = d->clock();
  bool wanted;
  std::uint64_t generation;
  Env env;
  Secret token;
  std::string preferred;
  int symbol, frame;
  Command command;
  bool history;
  int eaSymbol, historyFor;
  {
    std::lock_guard<std::mutex> g(d->lock);
    wanted = d->wanted;
    generation = d->generation;
    env = d->env;
    preferred = d->preferred;
    symbol = d->watchSymbol;
    frame = d->watchFrame;
    command = d->command;
    history = d->historyWanted;
    eaSymbol = d->eaWanted;
    historyFor = d->historyFor;
    if (generation != d->workerGeneration)
      token = d->token;
  }
  if (generation != d->workerGeneration) { // new sign-in or sign-out
    d->workerGeneration = generation;
    d->transport.reset();
    d->online = false;
    d->haveSymbol = d->haveFrame = -1;
    d->haveEa = -1;
    d->reconnect.signOut();
    if (wanted) {
      d->reconnect.signIn(now);
      // Keep our own copy of the token for reconnects.
      d->token = token;
    }
  }
  if (!wanted) {
    d->transport.reset();
    d->online = false;
    return;
  }
  if (!d->online) {
    bool link = d->linkUp();
    if (!d->reconnect.shouldAttempt(now, link)) {
      if (!link)
        d->publish([](View &v) {
          if (v.state != State::Refused)
            v.message = "Waiting for Wi-Fi";
        });
      return;
    }
    d->publish([](View &v) {
      if (v.state != State::Connecting)
        v.state = State::Retrying;
      v.message = "Connecting to OANDA";
    });
    d->transport = d->factory(env, d->token);
    if (!d->transport) {
      d->reconnect.attemptFailed(now);
      d->goOffline(State::Retrying, "HTTPS client could not start");
      return;
    }
    auto r = login(*d->transport, preferred);
    {
      std::lock_guard<std::mutex> g(d->lock);
      if (generation != d->generation)
        return; // signed out meanwhile
    }
    if (!r) {
      if (r.refused) {
        d->reconnect.rejected();
        {
          std::lock_guard<std::mutex> g(d->lock);
          d->wanted = false;
        }
        d->goOffline(State::Refused, r.error);
      } else {
        d->reconnect.attemptFailed(now);
        d->goOffline(State::Retrying, r.error);
      }
      return;
    }
    d->online = true;
    d->accountId = r.value->id;
    d->reconnect.connectedAt(now);
    d->nextPrice = d->nextAccount = d->nextCandles = d->nextEa = now;
    d->haveEa = -1;
    {
      std::lock_guard<std::mutex> g(d->lock);
      d->historyWanted = true;
    }
    Account a = *r.value;
    d->publish([&](View &v) {
      v.state = State::Online;
      v.account = a;
      v.message = "Signed in to " + a.id;
    });
    return;
  }
  // One request per step keeps each step short and the UI's commands prompt.
  if (command.kind != Command::None) {
    bool ok = false;
    std::string result = d->runCommand(command, ok, now);
    {
      std::lock_guard<std::mutex> g(d->lock);
      if (generation != d->generation)
        return;
      d->command = Command{};
      d->historyWanted = true;
      d->view.busy = false;
      d->view.result = result;
      d->view.resultOk = ok;
      d->view.resultSeq++;
      d->view.seq++;
    }
    d->nextAccount = now; // show the change straight away
    return;
  }
  if (now >= d->nextPrice) {
    d->nextPrice = now + priceMs;
    auto r = getPricing(*d->transport, d->accountId, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11});
    if (!d->handle(r, now))
      return;
    d->publish([&](View &v) {
      for (auto &q : *r.value)
        if (q.symbol >= 0 && q.symbol < instrumentCount)
          v.quotes[q.symbol] = q;
      v.quoteMs = now;
    });
    return;
  }
  if (now >= d->nextAccount) {
    d->nextAccount = now + accountMs;
    auto s = getSummary(*d->transport, d->accountId);
    if (!d->handle(s, now))
      return;
    auto t = getOpenTrades(*d->transport, d->accountId);
    if (!d->handle(t, now))
      return;
    auto p = getPending(*d->transport, d->accountId);
    if (!d->handle(p, now))
      return;
    d->publish([&](View &v) {
      v.account = *s.value;
      v.trades = std::move(*t.value);
      v.pending = std::move(*p.value);
    });
    return;
  }
  if (symbol >= 0 && frame >= 0 &&
      (symbol != d->haveSymbol || frame != d->haveFrame || now >= d->nextCandles)) {
    d->nextCandles = now + candleMs;
    auto c = getCandles(*d->transport, d->accountId, symbol, frame, candleCount);
    if (!d->handle(c, now))
      return;
    d->haveSymbol = symbol, d->haveFrame = frame;
    d->publish([&](View &v) {
      v.candleSymbol = symbol;
      v.candleFrame = frame;
      v.candles = std::move(*c.value);
    });
    return;
  }
  if (eaSymbol >= 0 && (eaSymbol != d->haveEa || now >= d->nextEa)) {
    d->nextEa = now + eaMs;
    auto c = getCandles(*d->transport, d->accountId, eaSymbol, 0, eaSymbol != d->haveEa ? eaHistory : eaCount);
    if (!d->handle(c, now))
      return;
    d->haveEa = eaSymbol;
    d->publish([&](View &v) {
      v.eaSymbol = eaSymbol;
      v.eaCandles = std::move(*c.value);
    });
    return;
  }
  if (historyFor >= 0) {
    auto c = getCandles(*d->transport, d->accountId, historyFor, 0, historyCount);
    {
      std::lock_guard<std::mutex> g(d->lock);
      if (d->historyFor == historyFor)
        d->historyFor = -1;
    }
    if (!d->handle(c, now)) {
      d->publish([](View &v) { v.historyLoading = false; });
      return;
    }
    d->publish([&](View &v) {
      v.historySymbol = historyFor;
      v.history = std::move(*c.value);
      v.historyLoading = false;
    });
    return;
  }
  if (history) {
    auto h = getClosed(*d->transport, d->accountId, 100);
    if (!d->handle(h, now))
      return;
    {
      std::lock_guard<std::mutex> g(d->lock);
      d->historyWanted = false;
    }
    d->publish([&](View &v) { v.closed = std::move(*h.value); });
  }
}

void *OandaBroker::run(void *self) {
  auto *b = static_cast<OandaBroker *>(self);
  while (b->d->running.load()) {
    b->step();
    usleep(100 * 1000);
  }
  return nullptr;
}

bool OandaBroker::start() {
  if (d->started)
    return true;
  d->running = true;
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  // TLS handshakes need far more than the Vita's small default stack.
  pthread_attr_setstacksize(&attr, 512 * 1024);
  d->started = pthread_create(&d->thread, &attr, run, this) == 0;
  pthread_attr_destroy(&attr);
  if (!d->started)
    d->running = false;
  return d->started;
}
void OandaBroker::stop() {
  if (!d || !d->started)
    return;
  d->running = false;
  pthread_join(d->thread, nullptr);
  d->started = false;
  d->transport.reset();
}
} // namespace vt
