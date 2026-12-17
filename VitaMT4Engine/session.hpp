#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
namespace vt {
using Id = std::uint64_t;
using Price = std::int64_t;
struct Profile {
  std::string server, symbol;
  Id login;
};
struct Quote {
  Price bid, ask;
  Id sequence, receivedMs;
};
struct Candle {
  Id utc;
  Price open, high, low, close;
};
struct Position {
  Id ticket;
  std::string symbol;
  int units;
  Price entry;
  bool pending;
};
struct Snapshot {
  Id login;
  std::string server, currency;
  Price balanceMinor, equityMinor;
  std::vector<Position> positions;
};
enum class Action { Buy, Sell, Modify, Cancel, Close };
struct Request {
  Id serial, ticket;
  Action action;
  int units;
  Price stop, target;
};
enum class State { Offline, Sync, Ready, Uncertain };
class Session {
  Profile profile;
  State state_ = State::Offline;
  Id epoch = 0, lastRequest = 0, lastSequence = 0;
  std::optional<Request> outstanding;
  std::optional<Snapshot> account_;
  std::optional<Quote> quote_;
  std::vector<Candle> bars_;

public:
  explicit Session(Profile p) : profile(p) {}
  State state() const { return state_; }
  const auto &account() const { return account_; }
  const auto &history() const { return bars_; }
  const auto &pending() const { return outstanding; }
  void disconnect();
  // Call only after the provider has verified the remote identity.
  Id authenticated(const std::string &server, Id login);
  bool sync(Id generation, Snapshot snapshot);
  bool update(Id generation, Quote q, Id now);
  bool fresh(Id now) const;
  bool history(Id generation, std::vector<Candle> bars);
  bool reserve(Id generation, Request request, Id now);
  bool reconcile(Id generation, Id serial, Snapshot authoritative);
};
const char *availability();
} // namespace vt
