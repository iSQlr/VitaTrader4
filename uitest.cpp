// OANDA through the UI: sign in from the form, see OANDA prices, send an
// order from the ticket, edit and close a trade, and stay read-only on live.
// The broker runs on a scripted fake server, stepped by hand.
#ifndef HOST_TEST
#define HOST_TEST
#endif
#include "main.cpp"
#include <cassert>
#include <fstream>
using vt::oanda::Request;
using vt::oanda::Response;

std::vector<Request> sent;
Response reply(long s, std::string b) { return {s, std::move(b), ""}; }
Response server(const Request &q) {
  sent.push_back(q);
  const std::string &p = q.path;
  auto has = [&](const char *s) { return p.find(s) != std::string::npos; };
  if (p == "/v3/accounts")
    return reply(200, R"({"accounts":[{"id":"101-004-1234567-001"}]})");
  if (has("/summary"))
    return reply(200, R"({"account":{"id":"101-004-1234567-001","currency":"USD","balance":"100000.00",
      "NAV":"100010.00","unrealizedPL":"10.00","marginUsed":"33.33","marginAvailable":"99976.67",
      "openTradeCount":1,"pendingOrderCount":1}})");
  if (has("/pricing"))
    return reply(200, R"({"prices":[
      {"instrument":"EUR_USD","tradeable":true,"time":"1700000000.0","bids":[{"price":"1.10521"}],"asks":[{"price":"1.10535"}]},
      {"instrument":"GBP_USD","tradeable":false,"time":"1700000000.0","bids":[{"price":"1.25000"}],"asks":[{"price":"1.25020"}]}]})");
  if (has("/candles")) {
    std::string c = R"({"candles":[)";
    for (int i = 0; i < 120; i++)
      c += (i ? "," : "") + std::string(R"({"complete":true,"time":")") + std::to_string(1700000000 + 300 * i) +
           R"(","mid":{"o":"1.10500","h":"1.10600","l":"1.10400","c":"1.10550"}})";
    return reply(200, c + "]}");
  }
  if (has("/openTrades"))
    return reply(200, R"({"trades":[{"id":"6397","instrument":"EUR_USD","price":"1.10528","openTime":"1700000000.0",
      "initialUnits":"-1000","currentUnits":"-1000","unrealizedPL":"0.07","realizedPL":"0",
      "stopLossOrder":{"price":"1.10900"}}]})");
  if (has("/pendingOrders"))
    return reply(200, R"({"orders":[{"id":"6400","type":"LIMIT","instrument":"GBP_USD","units":"5000","price":"1.24000"}]})");
  if (has("state=CLOSED"))
    return reply(200, R"({"trades":[{"id":"6390","instrument":"GBP_USD","price":"1.25000","initialUnits":"2000",
      "currentUnits":"0","realizedPL":"-3.10","averageClosePrice":"1.24845","closeTime":"1700000100.0"}]})");
  if (q.method == "POST")
    return reply(201, R"({"orderCreateTransaction":{"id":"20"},"orderFillTransaction":{"id":"21","price":"1.10535",
      "tradeOpened":{"tradeID":"21"}}})");
  if (q.method == "PUT")
    return reply(200, "{}");
  return reply(404, R"({"errorMessage":"no route"})");
}
struct Fake : vt::oanda::Transport {
  Response send(const Request &r) override { return server(r); }
};
std::uint64_t clockMs = 1000;
void pump(int steps = 12) { // worker steps with UI frames between them
  for (int i = 0; i < steps; i++) {
    broker->step();
    clockMs += 400;
    syncBroker();
    screen();
  }
}
const Request *last(const char *method) {
  for (auto it = sent.rbegin(); it != sent.rend(); ++it)
    if (it->method == method)
      return &*it;
  return nullptr;
}
int count(const char *method) {
  int n = 0;
  for (auto &r : sent)
    n += r.method == method;
  return n;
}

int main() {
  applyTheme();
  for (int i = 0; i < 20000; i++)
    e.advance();
  vt::Broker b([](vt::oanda::Env, const vt::Secret &) { return std::make_unique<Fake>(); },
               [] { return clockMs; }, [] { return true; }, [] { return 0x80000000u; });
  broker = &b;
  credEnv = {"uitest-vault.bin", "uitest-token.txt", {9, 9, 9}, [](std::uint8_t *o, std::size_t n) {
               for (std::size_t i = 0; i < n; i++)
                 o[i] = std::uint8_t(i * 37 + 11);
               return true;
             }, 10000};
  remove(credEnv.path.c_str());
  syncBroker();
  screen();
  assert(!online() && bidOf(0) == e.market[0].bid);

  // Import the token from a file; the file is deleted afterwards.
  { std::ofstream f(credEnv.tokenPath); f << "\xef\xbb\xbf  0123456789abcdef-0123456789abcdef  \r\nextra\n"; }
  go(5);
  input(SCE_CTRL_TRIANGLE);
  assert(credOpen);
  cred.field = creds::Import;
  input(SCE_CTRL_CROSS);
  assert(cred.work == creds::Screen::Importing);
  screen();
  creds::perform(cred, credEnv, clockMs);
  assert(cred.token.reveal() == "0123456789abcdef-0123456789abcdef");
  assert(!std::ifstream(credEnv.tokenPath).good());
  // A bad file is refused and still removed.
  { std::ofstream f(credEnv.tokenPath); f << "not a token!\n"; }
  creds::Screen probe;
  probe.work = creds::Screen::Importing;
  creds::perform(probe, credEnv, clockMs);
  assert(probe.token.empty() && !std::ifstream(credEnv.tokenPath).good());

  // Sign in.
  cred.field = creds::SignIn;
  input(SCE_CTRL_CROSS);
  assert(bv.state == vt::Broker::State::Off); // not yet synced
  pump();
  assert(online() && !bv.live && bv.account.id == "101-004-1234567-001");
  assert(cred.account == bv.account.id); // filled in, so it can be saved
  assert(bidOf(0) == 110521 && askOf(0) == 110535);
  // Save to the vault and unlock again.
  cred.passphrase = vt::Secret("correct horse");
  cred.field = creds::Save;
  input(SCE_CTRL_CROSS);
  creds::perform(cred, credEnv, clockMs);
  assert(cred.stored && cred.passphrase.empty());
  creds::Screen again;
  again.passphrase = vt::Secret("correct horse");
  again.work = creds::Screen::Unlocking;
  creds::perform(again, credEnv, clockMs);
  assert(again.unlocked && !again.live && again.account == "101-004-1234567-001" &&
         again.token.reveal() == "0123456789abcdef-0123456789abcdef");
  input(SCE_CTRL_CIRCLE);
  assert(!credOpen);

  // Every page draws from OANDA data.
  for (int p = 0; p < 6; p++) {
    go(p);
    pump(2);
  }
  go(1);
  for (int k = 0; k < studyCount; k++) {
    indicator = k;
    pump(1);
  }
  assert(bars().size() == 120);
  input(SCE_CTRL_SELECT); // drawings stay on the practice chart
  assert(!drawing && *notice);

  // Ticket: a market buy with SL 100 and TP 200 points from the ask.
  go(0);
  sym = 0;
  input(SCE_CTRL_SQUARE);
  assert(page == 2 && draft.symbol == 0);
  draft.sl = 100, draft.tp = 200;
  field = 5;
  input(SCE_CTRL_CROSS);
  assert(confirm);
  screen();
  int posts = count("POST");
  input(SCE_CTRL_CROSS);
  assert(!confirm && b.view().busy);
  pump(4);
  assert(count("POST") == posts + 1);
  auto order = vt::json::parse(last("POST")->body);
  assert(order);
  auto &o = (*order)["order"];
  assert(o["type"].str() == "MARKET" && o["instrument"].str() == "EUR_USD" && o["units"].str() == "1000");
  assert(o["stopLossOnFill"]["price"].str() == "1.10435" && o["takeProfitOnFill"]["price"].str() == "1.10735");
  assert(bv.resultOk && brokerNote.find("trade 21") != std::string::npos);
  // A sell stop: entry below the bid by the gap.
  go(2);
  draft = Order{};
  draft.symbol = 0, draft.type = 5, draft.size = 3, draft.distance = 50, draft.sl = 0, draft.tp = 0;
  draft.expiry = 60;
  field = 5;
  input(SCE_CTRL_CROSS);
  input(SCE_CTRL_CROSS);
  pump(4);
  auto stop = vt::json::parse(last("POST")->body).value()["order"];
  assert(stop["type"].str() == "STOP" && stop["units"].str() == "-3000" &&
         stop["price"].str() == "1.10471" && stop["timeInForce"].str() == "GTD" &&
         !stop.has("stopLossOnFill"));
  // No price yet for a symbol: nothing is sent.
  go(2);
  draft = Order{};
  draft.symbol = 3;
  field = 5;
  input(SCE_CTRL_CROSS);
  assert(!confirm && *notice);

  // Positions: the OANDA trade first, then the pending order.
  go(3);
  pump(2);
  assert(oandaLines().size() == 2 && oandaLines()[0].id == "6397" && oandaLines()[1].pending);
  input(SCE_CTRL_CROSS);
  assert(manage && oandaId == "6397" && draft.type == 1 && draft.sl == 372 && draft.tp == 0);
  draft.tp = 400;
  field = 2; // save levels
  input(SCE_CTRL_CROSS);
  assert(confirm);
  screen();
  input(SCE_CTRL_CROSS);
  pump(3);
  auto *put = last("PUT");
  assert(put && put->path.find("/trades/6397/orders") != std::string::npos);
  auto levels = vt::json::parse(put->body).value();
  assert(levels["stopLoss"]["price"].str() == "1.10900" && levels["takeProfit"]["price"].str() == "1.10128");
  // Close it.
  go(3);
  pump(1);
  input(SCE_CTRL_CROSS);
  field = 4;
  input(SCE_CTRL_CROSS);
  input(SCE_CTRL_CROSS);
  pump(3);
  put = last("PUT");
  assert(put->path.find("/trades/6397/close") != std::string::npos && put->body == "{\"units\":\"ALL\"}");
  // Cancel the pending order.
  go(3);
  pump(1);
  input(SCE_CTRL_DOWN);
  input(SCE_CTRL_CROSS);
  assert(oandaPending && oandaId == "6400");
  field = 4;
  input(SCE_CTRL_CROSS);
  input(SCE_CTRL_CROSS);
  pump(3);
  assert(last("PUT")->path.find("/orders/6400/cancel") != std::string::npos);
  // History shows closed trades.
  go(4);
  pump(2);
  assert(bv.closed.size() == 1 && bv.closed[0].realized == -310);
  input(SCE_CTRL_TRIANGLE); // the report is practice-only
  assert(!summary && *notice);

  // Live: signs in, shows data, refuses to trade.
  b.signIn(vt::oanda::Env::Live, cred.token, "");
  pump();
  assert(online() && bv.live);
  posts = count("POST");
  go(2);
  draft = Order{};
  field = 5;
  input(SCE_CTRL_CROSS);
  assert(!confirm && std::string(notice).find("Live trading is off") == 0);
  pump(4);
  assert(count("POST") == posts);

  // Sign out: the simulator comes back.
  go(5);
  input(SCE_CTRL_TRIANGLE);
  cred.field = creds::SignIn;
  input(SCE_CTRL_CROSS);
  pump(2);
  assert(!online() && bidOf(0) == e.market[0].bid);
  for (int p = 0; p < 6; p++) {
    go(p);
    screen();
  }
  broker = nullptr;
  remove(credEnv.path.c_str());
}
