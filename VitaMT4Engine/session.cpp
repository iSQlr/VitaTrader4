#include "session.hpp"
#include <algorithm>
#include <utility>
namespace vt {
const char *availability() {
  return "Exness MT4 offline   /   No protocol adapter or live trading";
}
void Session::disconnect() {
  ++epoch;
  account_.reset();
  quote_.reset();
  bars_.clear();
  lastSequence = 0;
  state_ = outstanding ? State::Uncertain : State::Offline;
}
Id Session::authenticated(const std::string &server, Id login) {
  disconnect();
  if (!login || login != profile.login || server.empty() ||
      server != profile.server || profile.symbol.empty())
    return 0;
  state_ = State::Sync;
  return epoch;
}
bool Session::sync(Id g, Snapshot s) {
  if (g != epoch || state_ != State::Sync || s.login != profile.login ||
      s.server != profile.server || s.currency.empty() ||
      s.positions.size() > 512)
    return false;
  std::vector<Id> ids;
  for (const auto &p : s.positions) {
    if (!p.ticket || p.units <= 0 || p.entry <= 0 || p.symbol.empty() ||
        std::find(ids.begin(), ids.end(), p.ticket) != ids.end())
      return false;
    ids.push_back(p.ticket);
  }
  account_ = std::move(s);
  state_ = outstanding ? State::Uncertain : State::Ready;
  return true;
}
bool Session::update(Id g, Quote q, Id now) {
  if (g != epoch || !account_ || q.sequence <= lastSequence || q.bid <= 0 ||
      q.ask < q.bid || q.receivedMs > now || now - q.receivedMs > 3000 ||
      (quote_ && q.receivedMs < quote_->receivedMs))
    return false;
  quote_ = q;
  lastSequence = q.sequence;
  return true;
}
bool Session::fresh(Id now) const {
  return quote_ && now >= quote_->receivedMs &&
         now - quote_->receivedMs <= 3000;
}
bool Session::history(Id g, std::vector<Candle> v) {
  if (g != epoch || !account_ || v.empty() || v.size() > 4096)
    return false;
  Id prev = 0;
  for (auto &b : v) {
    if (b.utc <= prev || b.low <= 0 || b.low > std::min(b.open, b.close) ||
        b.high < std::max(b.open, b.close))
      return false;
    prev = b.utc;
  }
  bars_ = std::move(v);
  return true;
}
bool Session::reserve(Id g, Request r, Id now) {
  if (g != epoch || state_ != State::Ready || !fresh(now) || outstanding ||
      r.serial <= lastRequest || r.units <= 0 || r.stop < 0 || r.target < 0)
    return false;
  if (r.action == Action::Buy || r.action == Action::Sell) {
    if (r.ticket)
      return false;
    bool buy = r.action == Action::Buy;
    if (r.stop && (buy ? r.stop >= quote_->bid : r.stop <= quote_->ask))
      return false;
    if (r.target && (buy ? r.target <= quote_->ask : r.target >= quote_->bid))
      return false;
  } else {
    if (r.action != Action::Cancel && r.action != Action::Close &&
        r.action != Action::Modify)
      return false;
    auto &v = account_->positions;
    auto it = std::find_if(v.begin(), v.end(), [&](auto &p) {
      return p.ticket == r.ticket && p.symbol == profile.symbol;
    });
    if (it == v.end() || r.units > it->units ||
        (r.action == Action::Cancel &&
         (!it->pending || r.units != it->units)) ||
        (r.action == Action::Close && it->pending))
      return false;
  }
  lastRequest = r.serial;
  outstanding = r;
  state_ = State::Uncertain;
  return true;
}
bool Session::reconcile(Id g, Id serial, Snapshot s) {
  if (g != epoch || !account_ || !outstanding || outstanding->serial != serial)
    return false;
  state_ = State::Sync;
  if (!sync(g, std::move(s))) {
    state_ = State::Uncertain;
    return false;
  }
  outstanding.reset();
  quote_.reset();
  state_ = State::Ready;
  return true;
}
} // namespace vt
