// OANDA through the UI: sign in from the form, see OANDA prices, send an
// order from the ticket, edit and close a trade, and stay read-only on live.
// The broker runs on a scripted fake server, stepped by hand.
#ifndef HOST_TEST
#define HOST_TEST
#endif
#include "main.cpp"
#include <cassert>
#include <fstream>
#include <random>
using vt::oanda::Request;
using vt::oanda::Response;

std::vector<Request> sent;
std::string m1Body;    // when set, the M1 candles the server returns
std::string extraTrade; // when set, appended to openTrades
int quoteMid = 0;       // when set, EUR_USD quotes around this price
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
  if (has("/pricing") && quoteMid)
    return reply(200, R"({"prices":[{"instrument":"EUR_USD","tradeable":true,"time":"1700000000.0","bids":[{"price":")" +
                          vt::json::decimal(quoteMid - 5, 5) + R"("}],"asks":[{"price":")" +
                          vt::json::decimal(quoteMid + 5, 5) + R"("}]}]})");
  if (has("/pricing"))
    return reply(200, R"({"prices":[
      {"instrument":"EUR_USD","tradeable":true,"time":"1700000000.0","bids":[{"price":"1.10521"}],"asks":[{"price":"1.10535"}]},
      {"instrument":"GBP_USD","tradeable":false,"time":"1700000000.0","bids":[{"price":"1.25000"}],"asks":[{"price":"1.25020"}]}]})");
  if (has("/candles") && has("granularity=M1&") && !m1Body.empty())
    return reply(200, m1Body);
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
      "stopLossOrder":{"price":"1.10900"}})" + extraTrade + "]}");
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

// M1 bars for the EA: quiet, optionally ending in a breakout, last one forming.
std::string m1(int n, bool breakout, long long start) {
  std::string c = R"({"candles":[)";
  for (int i = 0; i < n; i++) {
    bool last = breakout && i == n - 2;
    const char *ohlc = last ? R"("o":"1.10500","h":"1.10550","l":"1.10495","c":"1.10545")"
                            : R"("o":"1.10500","h":"1.10510","l":"1.10490","c":"1.10500")";
    c += (i ? "," : "") + std::string(R"({"complete":)") + (i == n - 1 ? "false" : "true") +
         R"(,"time":")" + std::to_string(start + 60 * i) + R"(","mid":{)" + ohlc + "}}";
  }
  return c + "]}";
}

// A trending and ranging M1 series, as in eatest.
vector<Bar> generated(int n) {
  std::mt19937 rng(11);
  vector<Bar> v;
  int p = 110000, drift = 0;
  for (int i = 0; i < n; i++) {
    if (i % 400 == 0)
      drift = int(rng() % 7) - 3;
    int o = p, step = int(rng() % 41) - 20 + drift;
    if (rng() % 150 == 0)
      step += (rng() % 2 ? 1 : -1) * int(60 + rng() % 80);
    p = clamp(p + step, 90000, 130000);
    v.push_back({o, max(o, p) + int(rng() % 12), min(o, p) - int(rng() % 12), p});
  }
  return v;
}
// Bars 0..n-1 as complete OANDA candles, plus one forming candle.
std::string candlesJson(const vector<Bar> &v, int n) {
  std::string c = R"({"candles":[)";
  for (int i = 0; i <= n; i++) {
    const Bar &b = v[min(i, int(v.size()) - 1)];
    auto px = [](int x) { return "\"" + vt::json::decimal(x, 5) + "\""; };
    c += (i ? "," : "") + std::string("{\"complete\":") + (i < n ? "true" : "false") + ",\"time\":\"" +
         std::to_string(1700000000 + 60LL * i) + "\",\"mid\":{\"o\":" + px(b.o) + ",\"h\":" + px(b.h) +
         ",\"l\":" + px(b.l) + ",\"c\":" + px(b.c) + "}}";
  }
  return c + "]}";
}

int main() {
  applyTheme();
  for (int i = 0; i < 20000; i++)
    e.advance();
  vt::OandaBroker b([](vt::oanda::Env, const vt::Secret &) { return std::make_unique<Fake>(); },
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
  cred.ctrader = false; // this test signs in to OANDA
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

  // EA on OANDA fxPractice: backtest from OANDA history, then trade a fresh signal.
  go(6);
  pump(1);
  bot.s = ea::Settings{};
  bot.s.symbol = 0, bot.s.strategy = ea::BollingerReversion, bot.s.profile = ea::Aggressive;
  bot.s.maxSpread = 20, bot.s.maxHold = 60;
  input(SCE_CTRL_TRIANGLE);
  assert(btWaiting);
  pump(6);
  eaFrame();
  assert(btOpen && !btWaiting && btBars == 120 && btSpread == 14);
  screen();
  input(SCE_CTRL_CIRCLE);
  assert(!btOpen);
  // A real series; the first bar where Bollinger reversion fires.
  auto series = generated(20000);
  ea::Context whole(series);
  int signalBar = -1;
  for (int i = 1000; i < int(series.size()) && signalBar < 0; i++)
    if (ea::signalAt(whole, ea::BollingerReversion, i).dir)
      signalBar = i;
  assert(signalBar > 0);
  ea::Signal expected = ea::signalAt(whole, ea::BollingerReversion, signalBar);
  m1Body = candlesJson(series, signalBar); // bars up to the one before the signal
  quoteMid = series[signalBar].c;
  pump(14); // the EA feed's first long fetch
  eaField = 10;
  input(SCE_CTRL_CROSS);
  assert(eaConfirm);
  screen();
  input(SCE_CTRL_CROSS);
  assert(eaActive() && botOnBroker);
  size_t eaStart = sent.size();
  posts = count("POST");
  for (int i = 0; i < 14; i++) {
    pump(1);
    eaFrame();
  }
  assert(count("POST") == posts); // nothing until a new bar closes
  m1Body = candlesJson(series, signalBar + 1); // the signal bar closes
  for (int i = 0; i < 16 && count("POST") == posts; i++) {
    pump(1);
    eaFrame();
  }
  assert(count("POST") == posts + 1 && bot.entries == 1);
  auto eaOrder = vt::json::parse(last("POST")->body).value()["order"];
  int entry = expected.dir > 0 ? quoteMid + 5 : quoteMid - 5;
  int stopPx = expected.stopPrice ? expected.stopPrice : entry - expected.dir * expected.stopDistance;
  long long riskPts = 1LL * (entry - stopPx) * expected.dir;
  // Aggressive: 2% of $100,010.00 over (risk + 2) cents per 0.01 lot, at most 1 lot.
  int lots = int(min<long long>(100, llround(10001000 * 0.02) / (riskPts + 2)));
  assert(eaOrder["units"].str() == std::to_string(1000LL * lots * expected.dir));
  assert(eaOrder["clientExtensions"]["id"].str().rfind("ea-", 0) == 0);
  assert(eaOrder["stopLossOnFill"]["price"].str() == vt::json::decimal(stopPx, 5));
  assert(eaOrder["takeProfitOnFill"]["price"].str() == vt::json::decimal(expected.targetPrice, 5));
  // OANDA now reports the EA's trade, opened long ago: the EA closes it once.
  extraTrade = R"(,{"id":"7001","instrument":"EUR_USD","price":"1.10535","openTime":"1700000000.0",
    "initialUnits":"1000","currentUnits":"1000","unrealizedPL":"0","realizedPL":"0",
    "clientExtensions":{"id":"ea-1700000000-1"}})";
  for (int i = 0; i < 12; i++) {
    pump(1);
    eaFrame();
  }
  int closes7001 = 0;
  for (size_t i = eaStart; i < sent.size(); i++) {
    closes7001 += sent[i].path.find("/trades/7001/close") != std::string::npos;
    assert(sent[i].path.find("/trades/6397/") == std::string::npos); // the manual trade
  }
  assert(closes7001 == 1 && bot.exits == 1);
  input(SCE_CTRL_SQUARE); // kill switch
  assert(!bot.running);
  extraTrade.clear();
  for (int i = 0; i < 6; i++) {
    pump(1);
    eaFrame();
  }
  assert(!eaActive());
  quoteMid = 0;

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
  // EA on the practice simulator.
  go(6);
  bot = ea::Runner{};
  bot.s.strategy = ea::EmaPullback, bot.s.profile = ea::Moderate, bot.s.maxSpread = 20, bot.s.cooldown = 0;
  eaField = 0;
  input(SCE_CTRL_RIGHT);
  assert(bot.s.strategy == ea::BollingerReversion);
  input(SCE_CTRL_LEFT);
  assert(bot.s.strategy == ea::EmaPullback);
  input(SCE_CTRL_TRIANGLE);
  assert(btOpen && btBars > 400 && btSpread == e.market[0].spread);
  long long sum = 0;
  for (auto &f : bt.fills)
    sum += f.cents;
  assert(sum == bt.net);
  screen();
  input(SCE_CTRL_CROSS);
  assert(!btOpen);
  eaField = 10;
  input(SCE_CTRL_CROSS);
  input(SCE_CTRL_CROSS);
  assert(bot.running && !botOnBroker);
  eaField = 2;
  input(SCE_CTRL_RIGHT); // locked while running
  assert(bot.s.profile == ea::Moderate && *notice);
  int maxOpen = 0;
  for (int m = 0; m < 3000; m++) {
    e.advance();
    eaFrame();
    int mine = int(simVenue.positions(bot.s.symbol).size());
    maxOpen = max(maxOpen, mine);
    for (auto &pos : simVenue.mine)
      assert(e.t * 60000LL - pos.second <= bot.s.maxHold * 1000LL + 60000);
    if (m % 500 == 0)
      screen();
  }
  std::printf("  simulator EA: %d entries, %d exits; %s\n", bot.entries, bot.exits, bot.last.c_str());
  assert(bot.entries > 0 && maxOpen <= 1);
  // Kill switch with a position open.
  for (int m = 0; m < 3000 && simVenue.positions(bot.s.symbol).empty(); m++) {
    e.advance();
    eaFrame();
  }
  input(SCE_CTRL_SQUARE);
  for (int i = 0; i < 3; i++)
    eaFrame();
  assert(!eaActive() && simVenue.positions(bot.s.symbol).empty() &&
         bot.status == "Stopped by kill switch");
  // Watchlist: hide all but EURUSD, Gold and the Nasdaq; Markets moves only through those.
  go(0);
  sym = 0;
  watchMask = storage::Settings::allSymbols;
  input(SCE_CTRL_TRIANGLE);
  assert(watchOpen && watchField == 0);
  for (int i = 1; i < symbolCount; i++) {
    input(SCE_CTRL_DOWN);
    if (i != 10 && i != 11)
      input(SCE_CTRL_CROSS);
  }
  screen();
  assert(watched() == std::vector<int>({0, 10, 11}));
  input(SCE_CTRL_CIRCLE);
  assert(!watchOpen);
  input(SCE_CTRL_DOWN);
  assert(sym == 10);
  input(SCE_CTRL_DOWN);
  assert(sym == 11);
  input(SCE_CTRL_DOWN);
  assert(sym == 0);
  screen();
  // The last one can't be hidden.
  watchMask = 1;
  input(SCE_CTRL_TRIANGLE);
  watchField = 0;
  input(SCE_CTRL_CROSS);
  assert(watchMask == 1 && *notice);
  input(SCE_CTRL_CIRCLE);
  watchMask = storage::Settings::allSymbols;
  // Reset Practice 1 to $5 at 1:500 from the Account page, then trade 0.01 lot.
  go(5);
  acctField = 0;
  input(SCE_CTRL_CROSS);
  assert(e.account == 0);
  input(SCE_CTRL_DOWN);
  input(SCE_CTRL_DOWN);
  assert(acctField == 2);
  while (startBalances[balanceChoice] != 5)
    input(SCE_CTRL_RIGHT);
  input(SCE_CTRL_DOWN);
  while (leverages[leverageChoice] != 500)
    input(SCE_CTRL_LEFT);
  input(SCE_CTRL_DOWN);
  input(SCE_CTRL_CROSS);
  assert(resetConfirm);
  screen();
  input(SCE_CTRL_CROSS);
  assert(!resetConfirm && e.book().balance == 500 && e.book().leverage == 500 && e.book().orders.empty());
  Order tiny;
  tiny.size = 1, tiny.sl = 0, tiny.tp = 0;
  assert(e.place(tiny));
  for (int k = 0; k < 30; k++)
    e.advance();
  e.closeAll();
  // History shows the overall P/L since the reset.
  go(4);
  screen();
  assert(e.book().realized == e.book().balance - 500);
  broker = nullptr;
  remove(credEnv.path.c_str());
}
