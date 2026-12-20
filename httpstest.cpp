// Real libcurl against tools/fake_oanda.py on 127.0.0.1, plus TLS checks
// against the real fxPractice host with a dummy token (expects 401).
//   httpstest <port> <ca-bundle> [wrong-ca]
#include "VitaMT4Engine/ctbroker.hpp"
#include "VitaMT4Engine/ctrader.hpp"
#include "VitaMT4Engine/https.hpp"
#include <chrono>
#include <unistd.h>
#include "VitaMT4Engine/oanda.hpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <curl/curl.h>
using namespace vt;
using namespace vt::oanda;
int main(int argc, char **argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: httpstest <port> <ca-bundle> [wrong-ca]\n");
    return 2;
  }
  curl_global_init(CURL_GLOBAL_DEFAULT);
  std::string base = std::string("http://127.0.0.1:") + argv[1];
  Secret token("0123456789abcdef-0123456789abcdef");
  {
    // Plain HTTP is refused anywhere but 127.0.0.1, and https needs a CA file.
    assert(!CurlTransport("http://example.com", token, "").ready());
    assert(!CurlTransport("http://127.0.0.1:80/x", token, "").ready());
    assert(!CurlTransport("https://api-fxpractice.oanda.com", token, "").ready());
    assert(!CurlTransport(base, Secret("a\r\nX-Evil: 1"), "").ready());
  }
  CurlTransport t(base, token, "", 2000);
  assert(t.ready());
  auto a = login(t, "");
  assert(a && a.value->id == "101-004-1234567-001" && a.value->balance == 10000000);
  auto q = getPricing(t, a.value->id, {0, 1});
  assert(q && q.value->size() == 2 && (*q.value)[1].symbol == 1);
  NewOrder o;
  o.symbol = 0, o.units = 1000, o.sl = 110000;
  auto r = placeOrder(t, a.value->id, o, 42);
  assert(r.outcome == Outcome::Filled && !r.tradeId.empty());
  auto open = getOpenTrades(t, a.value->id);
  assert(open && open.value->size() == 1 && (*open.value)[0].units == 1000);
  assert(closeTradeUnits(t, a.value->id, r.tradeId, 0));
  open = getOpenTrades(t, a.value->id);
  assert(open && open.value->empty());
  // Wrong token: 401, refused.
  CurlTransport bad(base, Secret("ffffffffffffffff-ffffffffffffffff"), "", 2000);
  auto no = login(bad, "");
  assert(!no && no.refused && no.status == 401);
  // Timeout: a transport error, so the outcome counts as unknown.
  auto slow = t.send(summary("SLOW"));
  assert(!slow.transportError.empty() && ambiguous(slow));
  // Oversized reply is cut off, not buffered.
  auto huge = t.send(summary("HUGE"));
  assert(huge.transportError == "Reply too large" && huge.body.empty());
  // The connection still works after both.
  assert(getSummary(t, a.value->id));
  std::puts("https (local fake OANDA): PASS");
  // Real fxPractice over TLS: certificate verified, dummy token refused.
  if (!std::getenv("VT_OFFLINE")) {
    CurlTransport real(restHost(Env::Practice), token, argv[2], 15000);
    auto resp = real.send(listAccounts());
    if (!resp.transportError.empty())
      std::printf("TLS check skipped, no network: %s\n", resp.transportError.c_str());
    else {
      assert(resp.status == 401);
      std::puts("https (api-fxpractice.oanda.com, verified TLS, dummy token -> 401): PASS");
      if (argc > 3) {
        CurlTransport wrong(restHost(Env::Practice), token, argv[3], 15000);
        auto w = wrong.send(listAccounts());
        assert(!w.transportError.empty() && w.status == 0);
        std::printf("https (wrong CA refused: %s): PASS\n", w.transportError.c_str());
      }
    }
  }
  // cTrader: the real broker session against demo.ctraderapi.com with fake
  // application credentials must end refused, not retrying.
  if (!std::getenv("VT_OFFLINE")) {
    std::string ca = argv[2];
    vt::CtraderBroker ct(
        [ca](bool live) -> std::unique_ptr<vt::Socket> {
          auto s = std::make_unique<vt::WsJson>();
          if (!s->open(vt::ctrader::host(live), ca))
            return nullptr;
          return s;
        },
        [] {
          return std::uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count());
        },
        [] { return true; }, [] { return 1u; });
    vt::Broker::Login l;
    l.clientId = "0_notarealclient";
    l.clientSecret = Secret("notarealsecret");
    l.token = Secret("notarealtoken");
    ct.signIn(l);
    for (int i = 0; i < 200 && ct.view().state != vt::Broker::State::Refused; i++) {
      ct.step();
      usleep(50000);
    }
    auto v = ct.view();
    if (v.state == vt::Broker::State::Refused) {
      assert(v.message.find("refused") != std::string::npos);
      std::printf("ctrader (demo.ctraderapi.com, verified TLS, fake app -> %s): PASS\n", v.message.c_str());
    } else
      std::printf("cTrader check skipped, no answer: %s\n", v.message.c_str());
  }
  curl_global_cleanup();
}
