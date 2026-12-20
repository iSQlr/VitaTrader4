#ifndef HOST_TEST
#define HOST_TEST
#endif
#include "main.cpp"
#include <cassert>
#include <random>
int main() {
  applyTheme();
  for (int i = 0; i < 345600; i++)
    e.advance();
  input(SCE_CTRL_SQUARE);
  for (int i = 0; i < 5; i++)
    input(SCE_CTRL_DOWN);
  input(SCE_CTRL_CROSS);
  assert(confirm && e.book().orders.empty());
  input(SCE_CTRL_CROSS);
  assert(e.book().orders.size() == 1);
  input(SCE_CTRL_CROSS);
  assert(manage);
  for (int i = 0; i < 4; i++)
    input(SCE_CTRL_DOWN);
  input(SCE_CTRL_CROSS);
  input(SCE_CTRL_CROSS);
  assert(e.book().orders.empty());
  std::mt19937 rng(123);
  for (int i = 0; i < 25000; i++) {
    input(1u << (rng() % 11));
    if (textField >= 0) // no keyboard on the host: cancel it
      textEntered("", false);
    cred.work = creds::Screen::Idle;
    if (!paused && page != 2 && !manage) {
      e.advance();
      input(0);
    }
    screen();
    assert(page >= 0 && page < tabCount && sym >= 0 && sym < symbolCount);
    eaFrame();
  }
  // Draw every study on every period, at both ends of the history.
  go(1);
  drawing = false;
  for (int k = 0; k < studyCount; k++)
    for (int f = 0; f < 9; f++)
      for (int off : {0, 512}) {
        indicator = k, frame = f, offset = off;
        screen();
        input(SCE_CTRL_TRIANGLE);
        assert(indicator == (k + 1) % studyCount);
      }
  // Drawings: place several, select, redraw and delete.
  go(1);
  tool = 1;
  selected = anchor = -1;
  frame = 1;
  offset = 0;
  auto &list = e.marks[sym][frame];
  for (auto &m : list)
    m = {};
  input(SCE_CTRL_SELECT);
  assert(drawing && tool == 1);
  for (int k = 0; k < maxMarks; k++) {
    input(SCE_CTRL_DOWN);
    input(SCE_CTRL_CROSS); // horizontal level, one point
    assert(list[k].tool == 1 && drawing);
  }
  input(SCE_CTRL_CROSS);
  assert(*notice); // full
  screen();
  input(SCE_CTRL_SQUARE);
  input(SCE_CTRL_SQUARE);
  assert(selected == 1);
  input(SCE_CTRL_TRIANGLE);
  assert(!list[1].tool && selected == -1);
  input(SCE_CTRL_TRIANGLE); // tool -> vertical
  input(SCE_CTRL_TRIANGLE); // tool -> trend (two points)
  assert(tool == 3);
  input(SCE_CTRL_CROSS);
  assert(anchor >= 0 && !list[1].tool);
  screen();
  for (int k = 0; k < 10; k++)
    input(SCE_CTRL_RIGHT);
  screen(); // the chart maps the cursor to a bar each frame
  input(SCE_CTRL_CROSS);
  assert(list[1].tool == 3 && list[1].b > list[1].a && anchor < 0);
  input(SCE_CTRL_SQUARE); // select first drawing and redraw it elsewhere
  assert(selected == 0);
  int before = list[0].p;
  for (int k = 0; k < 20; k++)
    input(SCE_CTRL_UP);
  screen();
  input(SCE_CTRL_CROSS);
  assert(list[0].tool == 1 && list[0].p != before && selected == -1);
  input(SCE_CTRL_CIRCLE);
  assert(!drawing);
  // Alerts fire once and are removed.
  list[2] = {6, 0, 0, e.market[sym].bid, e.market[sym].bid};
  assert(checkAlerts() == sym && !list[2].tool && checkAlerts() == -1);
  // High-contrast theme toggles on the Accounts tab and redraws.
  go(5);
  contrast = 0;
  applyTheme();
  input(SCE_CTRL_SQUARE);
  assert(contrast == 1 && as_theme_mode() == AS_MODE_OLED);
  style = 0;
  go(1);
  screen();
  go(5);
  input(SCE_CTRL_SQUARE);
  assert(contrast == 0 && as_theme_mode() == AS_MODE_DUSK);
  // Credential form: opens from Accounts, keyboard text fills fields.
  remove("controls-vault.bin");
  credEnv = {"controls-vault.bin", "controls-token.txt", {1, 2, 3}, nullptr};
  go(5);
  input(SCE_CTRL_TRIANGLE);
  assert(credOpen && !cred.stored);
  cred = creds::Screen{};
  screen();
  assert(cred.ctrader); // cTrader is the default broker
  input(SCE_CTRL_CROSS); // broker toggles
  assert(!cred.ctrader && textField < 0);
  input(SCE_CTRL_RIGHT);
  assert(cred.ctrader);
  input(SCE_CTRL_DOWN);
  input(SCE_CTRL_CROSS); // environment toggles
  assert(cred.live);
  input(SCE_CTRL_LEFT);
  assert(!cred.live && cred.field == creds::Environment);
  input(SCE_CTRL_DOWN);
  input(SCE_CTRL_CROSS);
  assert(textField == creds::Account);
  input(SCE_CTRL_DOWN); // ignored while the keyboard is open
  assert(cred.field == creds::Account);
  textEntered("5123456", true);
  assert(cred.account == "5123456" && textField < 0);
  input(SCE_CTRL_CROSS);
  textEntered("51-x", true); // refused
  assert(cred.account == "5123456" && !cred.message.empty());
  input(SCE_CTRL_DOWN);
  input(SCE_CTRL_CROSS);
  assert(textField == creds::ClientId);
  textEntered("12345_abcdefgh", true);
  assert(cred.clientId == "12345_abcdefgh");
  input(SCE_CTRL_DOWN);
  input(SCE_CTRL_CROSS);
  assert(textField == creds::ClientSecret);
  textEntered("s3cr3t-value", true);
  assert(cred.clientSecret.reveal() == "s3cr3t-value");
  input(SCE_CTRL_DOWN);
  input(SCE_CTRL_CROSS);
  assert(textField == creds::Token);
  textEntered("abc", false); // cancelled
  assert(cred.token.empty());
  input(SCE_CTRL_RIGHT); // right column, same row
  assert(cred.field == creds::Forget);
  input(SCE_CTRL_UP);
  assert(cred.field == creds::Unlock);
  input(SCE_CTRL_CROSS);
  assert(cred.work == creds::Screen::Idle && !cred.message.empty()); // no passphrase
  input(SCE_CTRL_UP);
  input(SCE_CTRL_UP);
  assert(cred.field == creds::SignIn);
  input(SCE_CTRL_CROSS); // no token yet
  assert(cred.message.find("token") != std::string::npos);
  cred.token = vt::Secret("0123456789abcdef0123456789");
  input(SCE_CTRL_CROSS); // no broker in this test
  assert(cred.message.find("not available") != std::string::npos);
  // OANDA ignores the cTrader app fields.
  cred.ctrader = false;
  cred.field = creds::ClientId;
  input(SCE_CTRL_CROSS);
  assert(textField < 0 && cred.message.find("OANDA") == 0);
  cred.ctrader = true;
  cred.field = creds::Forget;
  input(SCE_CTRL_CROSS);
  assert(cred.confirmForget);
  screen();
  input(SCE_CTRL_CIRCLE);
  assert(!cred.confirmForget && credOpen);
  input(SCE_CTRL_UP);
  input(SCE_CTRL_UP);
  input(SCE_CTRL_CROSS);
  assert(cred.work == creds::Screen::Saving);
  screen();
  input(SCE_CTRL_CIRCLE); // busy: ignored until the work runs
  assert(credOpen);
  cred.work = creds::Screen::Idle;
  input(SCE_CTRL_CIRCLE);
  assert(!credOpen);
  input(SCE_CTRL_TRIANGLE);
  go(0);
  assert(!credOpen);
}
