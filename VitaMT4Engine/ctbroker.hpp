#pragma once
// cTrader Open API session (for example an IC Markets cTrader account).
//
// One WebSocket per session. After connecting it authorises the application
// (client ID and secret), lists the token's accounts, authorises the chosen
// one, reads the trader, assets and symbols, subscribes to prices, then keeps
// positions, orders and P/L fresh by reconciling every few seconds.
//
// Same safety rules as OandaBroker:
//  - an order is sent once, labelled with its client ID; if no execution
//    event answers it within 20 s, the account is reconciled and the order or
//    position is looked up by that label, never resent;
//  - live accounts are read-only;
//  - refused credentials stop reconnecting until the user signs in again.
#include "broker.hpp"
#include "wsjson.hpp"
namespace vt {
class CtraderBroker : public Broker {
public:
  // Opens a connected socket to ctrader::host(live), or returns null.
  using Factory = std::function<std::unique_ptr<Socket>(bool live)>;
  static constexpr std::uint64_t heartbeatMs = 10000, handshakeMs = 20000, commandMs = 20000,
                                 reconcileMs = 3000;
  CtraderBroker(Factory f, Clock c, LinkUp l, Reconnect::Random r);
  ~CtraderBroker() override;
  CtraderBroker(const CtraderBroker &) = delete;
  CtraderBroker &operator=(const CtraderBroker &) = delete;
  void signIn(const Login &l) override;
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
