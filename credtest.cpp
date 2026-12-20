#include "credentials.hpp"
#include <cassert>
#include <cstdio>
#include <openssl/rand.h>
static bool rng(std::uint8_t *o, std::size_t n) {
  return RAND_bytes(o, int(n)) == 1;
}
static bool has(const std::string &s, const char *part) {
  return s.find(part) != std::string::npos;
}
int main() {
  using namespace creds;
  const std::string token = "0123456789abcdef0123456789abcdef-fedcba9876543210fedcba9876543210";
  Env env{"credtest.bin", "credtest-token.txt", {9, 8, 7, 6}, rng, 10000};
  remove(env.path.c_str());
  Screen s;
  assert(s.ctrader);
  s.ctrader = false; // this part signs in to OANDA
  // Field validation.
  assert(!enter(s, Account, "101-abc") && s.account.empty() && !s.message.empty());
  assert(enter(s, Account, "") && s.account.empty()); // blank: first account on the token
  assert(!enter(s, Token, "short") && s.token.empty());
  assert(!enter(s, Token, "0123456789abcdef 0123456789abcdef") && s.token.empty());
  assert(enter(s, Token, token + " \r\n") && s.token.reveal() == token);
  assert(signInProblem(s) == nullptr);
  s.work = Screen::Saving;
  perform(s, env, 0);
  assert(!s.stored && has(s.message, "Sign in once"));
  enter(s, Account, "101-004-1234567-001");
  enter(s, Passphrase, "12345");
  s.work = Screen::Saving;
  perform(s, env, 0);
  assert(!s.stored && has(s.message, "6 characters"));
  enter(s, Passphrase, "long passphrase");
  s.live = true;
  // Save: file written and sealed; the passphrase is wiped from memory.
  s.work = Screen::Saving;
  perform(s, env, 0);
  assert(s.stored && !s.unlocked && s.work == Screen::Idle && s.passphrase.empty());
  auto file = vt::vault::load(env.path);
  assert(file && !has(std::string(file->begin(), file->end()), "0123456789abcdef") &&
         !has(std::string(file->begin(), file->end()), "101-004"));
  // Unlock with the wrong passphrase, then throttling, then success.
  Screen fresh;
  fresh.stored = true;
  for (int i = 0; i < 3; i++) {
    enter(fresh, Passphrase, "wrong passphrase");
    fresh.work = Screen::Unlocking;
    perform(fresh, env, 1000);
    assert(!fresh.unlocked && has(fresh.message, "Wrong passphrase") && fresh.passphrase.empty());
  }
  enter(fresh, Passphrase, "long passphrase");
  fresh.work = Screen::Unlocking;
  perform(fresh, env, 1500); // within the 1 s wait after 3 failures
  assert(!fresh.unlocked && has(fresh.message, "Too many"));
  enter(fresh, Passphrase, "long passphrase");
  fresh.work = Screen::Unlocking;
  perform(fresh, env, 2000);
  assert(fresh.unlocked && fresh.live && fresh.account == "101-004-1234567-001" &&
         fresh.token.reveal() == token);
  // Another device's binding cannot open it.
  Env other = env;
  other.binding = {1};
  Screen thief;
  enter(thief, Passphrase, "long passphrase");
  thief.work = Screen::Unlocking;
  perform(thief, other, 0);
  assert(!thief.unlocked);
  // Token import: first line only, whitespace and BOM trimmed, file removed.
  {
    FILE *f = std::fopen(env.tokenPath.c_str(), "wb");
    std::fprintf(f, "\xef\xbb\xbf%s\nsecond line\n", token.c_str());
    std::fclose(f);
  }
  Screen imp;
  imp.work = Screen::Importing;
  perform(imp, env, 0);
  assert(imp.token.reveal() == token && !std::fopen(env.tokenPath.c_str(), "rb"));
  imp.work = Screen::Importing;
  perform(imp, env, 0);
  assert(has(imp.message, "No sign-in file") && imp.token.reveal() == token);
  // cTrader: the app's ID and secret are needed, and a key=value file fills everything.
  Screen ct;
  ct.token = vt::Secret(token);
  assert(has(signInProblem(ct), "client ID"));
  {
    FILE *f = std::fopen(env.tokenPath.c_str(), "wb");
    std::fprintf(f, "# from openapi.ctrader.com\r\nclient_id = 12345_AbCdEf\nCLIENT_SECRET=Sec-ret_123\n"
                    "access_token=%s\naccount=5123456\nenvironment=demo\nbroker=ctrader\nnonsense\n",
                 token.c_str());
    std::fclose(f);
  }
  ct = Screen{};
  ct.work = Screen::Importing;
  perform(ct, env, 0);
  assert(ct.clientId == "12345_AbCdEf" && ct.clientSecret.reveal() == "Sec-ret_123" &&
         ct.token.reveal() == token && ct.account == "5123456" && ct.ctrader && !ct.live);
  assert(has(ct.message, "Imported 6") && !std::fopen(env.tokenPath.c_str(), "rb"));
  assert(signInProblem(ct) == nullptr);
  // Saved and unlocked again: everything comes back, nothing readable on disk.
  ct.passphrase = vt::Secret("another passphrase");
  ct.live = true;
  ct.work = Screen::Saving;
  perform(ct, env, 0);
  assert(ct.stored);
  auto sealed = vt::vault::load(env.path);
  std::string disk(sealed->begin(), sealed->end());
  assert(!has(disk, "Sec-ret") && !has(disk, "12345_AbCdEf") && !has(disk, "5123456"));
  Screen back;
  back.passphrase = vt::Secret("another passphrase");
  back.work = Screen::Unlocking;
  perform(back, env, 0);
  assert(back.unlocked && back.ctrader && back.live && back.account == "5123456" &&
         back.clientId == "12345_AbCdEf" && back.clientSecret.reveal() == "Sec-ret_123" &&
         back.token.reveal() == token);
  // Forget erases the file and the in-memory copy.
  forget(fresh, env.path);
  assert(!vt::vault::load(env.path) && fresh.token.empty() && fresh.account.empty() &&
         !fresh.unlocked);
  Screen none;
  enter(none, Passphrase, "long passphrase");
  none.work = Screen::Unlocking;
  perform(none, env, 0);
  assert(none.message == "No saved sign-in");
}
