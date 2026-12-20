#pragma once
// Broker sessions. OandaBroker is the OANDA v20 session: signs in, keeps prices, the account summary,
// trades, orders and the watched chart's candles fresh, and runs one user
// command at a time. The UI thread only calls the public methods; everything
// that touches the network runs in step(), on the worker thread (or directly
// from tests).
//
// Safety rules:
//  - An order is sent once. If its reply is lost, the order is looked up by
//    its client ID; if that is unknown too, the user is told to check before
//    trying again. Nothing is ever resent automatically.
//  - Orders, closes and edits are refused on the live environment: this build
//    trades on fxPractice only.
//  - A refused token stops reconnecting until the user signs in again.
#include "oanda.hpp"
#include "reconnect.hpp"
#include "vault.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
namespace vt {
// A broker session as the UI sees it. OandaBroker and CtraderBroker
// implement it; prices are integers in 1e-5 and money is in cents.
class Broker {
public:
  using Clock = std::function<std::uint64_t()>; // monotonic milliseconds
  using LinkUp = std::function<bool()>;
  enum class State { Off, Connecting, Online, Retrying, Refused };
  struct Login {
    bool live = false;
    std::string account;          // OANDA account ID or cTrader account number
    Secret token;                 // OANDA API token or cTrader access token
    std::string clientId;         // cTrader Open API application
    Secret clientSecret;
  };
  struct Command {
    enum Kind { None, Order, Close, Modify, Cancel } kind = None;
    oanda::NewOrder order;
    std::string id;            // trade or order ID
    std::int64_t units = 0;    // Close: 0 = all
    std::int64_t sl = 0, tp = 0;
  };
  struct View {
    State state = State::Off;
    std::string message;
    std::string venue;         // "OANDA fxPractice", "IC Markets cTrader demo"
    bool live = false;
    oanda::Account account;
    oanda::Quote quotes[oanda::instrumentCount]; // by symbol index
    std::uint64_t quoteMs = 0; // when prices last arrived
    std::vector<oanda::Trade> trades, closed;
    std::vector<oanda::Pending> pending;
    int candleSymbol = -1, candleFrame = -1;
    std::vector<oanda::Candle> candles;
    int eaSymbol = -1;                        // M1 bars for the EA
    std::vector<oanda::Candle> eaCandles;
    int historySymbol = -1;                   // M1 history for a backtest
    std::vector<oanda::Candle> history;
    bool historyLoading = false;
    bool busy = false;          // a command is waiting or running
    std::string result;         // outcome of the last command
    bool resultOk = false;
    std::uint64_t resultSeq = 0; // increases with each finished command
    std::uint64_t seq = 0;       // increases with every change
  };
  static constexpr std::uint64_t priceMs = 1000, accountMs = 3000,
                                 candleMs = 15000;
  // The EA's M1 feed starts with enough bars for an M15 EMA 200, then tops up.
  static constexpr int candleCount = 300, eaHistory = 3600, eaCount = 60, historyCount = 5000;
  static constexpr std::uint64_t eaMs = 5000;
  virtual ~Broker() = default;

  // ---- UI thread
  virtual void signIn(const Login &l) = 0;
  virtual void signOut() = 0;
  virtual void watch(int symbol, int frame) = 0;
  // False (with a reason in `why`) when it can't be queued.
  virtual bool submit(const Command &c, std::string &why) = 0;
  virtual void refreshHistory() = 0;
  virtual void watchEa(int symbol) = 0; // -1 stops the EA feed
  virtual void loadHistory(int symbol) = 0;
  virtual View view() const = 0;
  virtual std::uint64_t seq() const = 0;
  // Runs step() on a thread until stop().
  virtual bool start() = 0;
  virtual void stop() = 0;
  // ---- worker
  virtual void step() = 0;
};
const char *stateName(Broker::State s);

class OandaBroker : public Broker {
public:
  using Factory =
      std::function<std::unique_ptr<oanda::Transport>(oanda::Env, const Secret &)>;
  OandaBroker(Factory f, Clock c, LinkUp l, Reconnect::Random r);
  ~OandaBroker() override;
  OandaBroker(const OandaBroker &) = delete;
  OandaBroker &operator=(const OandaBroker &) = delete;
  void signIn(const Login &l) override;
  void signIn(oanda::Env env, const Secret &token, const std::string &account);
  void signOut() override;
  void watch(int symbol, int frame) override;
  bool submit(const Command &c, std::string &why) override;
  void refreshHistory() override;
  void watchEa(int symbol) override;
  void loadHistory(int symbol) override;
  View view() const override;
  std::uint64_t seq() const override;
  bool start() override;
  void stop() override;
  void step() override;

private:
  static void *run(void *self);
  struct Impl;
  std::unique_ptr<Impl> d;
};
} // namespace vt
