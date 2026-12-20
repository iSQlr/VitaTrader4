// Real libcurl against tools/fake_oanda.py on 127.0.0.1, plus TLS checks
// against the real fxPractice host with a dummy token (expects 401).
//   httpstest <port> <ca-bundle> [wrong-ca]
#include "VitaMT4Engine/https.hpp"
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
  curl_global_cleanup();
}
