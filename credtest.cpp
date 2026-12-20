#include "credentials.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <openssl/rand.h>
static bool rng(std::uint8_t *o, std::size_t n) {
  return RAND_bytes(o, int(n)) == 1;
}
int main() {
  using namespace creds;
  Env env{"credtest.bin", {9, 8, 7, 6}, rng, 10000};
  remove(env.path.c_str());
  Screen s;
  // Field validation.
  assert(!enter(s, Login, "12a") && s.login.empty() && *s.message);
  assert(enter(s, Server, "Exness-MT4Trial7") && enter(s, Login, "81234567"));
  s.work = Screen::Saving;
  perform(s, env, 0);
  assert(!s.stored && !strcmp(s.message, "Enter the account password"));
  enter(s, Password, "hunter2!");
  enter(s, Passphrase, "12345");
  s.work = Screen::Saving;
  perform(s, env, 0);
  assert(!s.stored && strstr(s.message, "6 characters"));
  enter(s, Login, "0");
  enter(s, Passphrase, "long passphrase");
  s.work = Screen::Saving;
  perform(s, env, 0);
  assert(!s.stored && strstr(s.message, "account number"));
  enter(s, Login, "81234567");
  // Save: file written, secrets wiped from memory.
  s.work = Screen::Saving;
  perform(s, env, 0);
  assert(s.stored && !s.unlocked && s.work == Screen::Idle);
  assert(s.password.empty() && s.passphrase.empty());
  auto file = vt::vault::load(env.path);
  assert(file && std::string(file->begin(), file->end()).find("hunter2") ==
                     std::string::npos);
  // Unlock with the wrong passphrase, then throttling, then success.
  Screen fresh;
  fresh.stored = true;
  for (int i = 0; i < 3; i++) {
    enter(fresh, Passphrase, "wrong passphrase");
    fresh.work = Screen::Unlocking;
    perform(fresh, env, 1000);
    assert(!fresh.unlocked && strstr(fresh.message, "Wrong passphrase"));
    assert(fresh.passphrase.empty());
  }
  enter(fresh, Passphrase, "long passphrase");
  fresh.work = Screen::Unlocking;
  perform(fresh, env, 1500); // within the 1 s wait after 3 failures
  assert(!fresh.unlocked && strstr(fresh.message, "Too many"));
  enter(fresh, Passphrase, "long passphrase");
  fresh.work = Screen::Unlocking;
  perform(fresh, env, 2000);
  assert(fresh.unlocked && fresh.server == "Exness-MT4Trial7" &&
         fresh.login == "81234567" && fresh.password.reveal() == "hunter2!");
  // Another device's binding cannot open it.
  Env other = env;
  other.binding = {1};
  Screen thief;
  enter(thief, Passphrase, "long passphrase");
  thief.work = Screen::Unlocking;
  perform(thief, other, 0);
  assert(!thief.unlocked);
  // Forget erases the file and the in-memory copy.
  forget(fresh, env.path);
  assert(!vt::vault::load(env.path) && fresh.password.empty() &&
         fresh.server.empty() && !fresh.unlocked);
  Screen none;
  enter(none, Passphrase, "long passphrase");
  none.work = Screen::Unlocking;
  perform(none, env, 0);
  assert(!strcmp(none.message, "No saved credentials"));
}
