#pragma once
// Background OANDA session: signs in, keeps prices, the account summary,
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
class Broker {
public:
  using Factory =
      std::function<std::unique_ptr<oanda::Transport>(oanda::Env, const Secret &)>;
  using Clock = std::function<std::uint64_t()>; // monotonic milliseconds
  using LinkUp = std::function<bool()>;
  enum class State { Off, Connecting, Online, Retrying, Refused };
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
    bool live = false;
    oanda::Account account;
    oanda::Quote quotes[6];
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
  static constexpr int candleCount = 300, eaCount = 120, historyCount = 5000;
  static constexpr std::uint64_t eaMs = 5000;

  Broker(Factory f, Clock c, LinkUp l, Reconnect::Random r);
  ~Broker();
  Broker(const Broker &) = delete;
  Broker &operator=(const Broker &) = delete;

  // ---- UI thread
  void signIn(oanda::Env env, const Secret &token, const std::string &account);
  void signOut();
  void watch(int symbol, int frame);
  // False (with a reason in `why`) when it can't be queued.
  bool submit(const Command &c, std::string &why);
  void refreshHistory();
  void watchEa(int symbol); // -1 stops the EA feed
  void loadHistory(int symbol);
  View view() const;
  std::uint64_t seq() const;
  // Runs step() on a thread every 100 ms until stop().
  bool start();
  void stop();

  // ---- worker
  void step();

private:
  static void *run(void *self);
  struct Impl;
  std::unique_ptr<Impl> d;
};
const char *stateName(Broker::State s);
} // namespace vt
