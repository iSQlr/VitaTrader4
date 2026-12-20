#include "VitaMT4Engine/reconnect.hpp"
#include "VitaMT4Engine/vault.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <openssl/rand.h>
using namespace vt;
static bool rng(std::uint8_t *o, std::size_t n) {
  return RAND_bytes(o, int(n)) == 1;
}
static bool brokenRng(std::uint8_t *, std::size_t) { return false; }
static std::uint32_t seq = 0;
static std::uint32_t fixed() { return seq; }
int main() {
  using vault::Error;
  constexpr std::uint32_t it = 10000; // fast for tests
  Credential c;
  c.server = "practice";
  c.account = "101-004-1234567-001";
  c.password = Secret("pa ss\x01\xffword");
  Secret pin("246810"), wrong("246811");
  vault::Bytes dev{1, 2, 3, 4}, other{1, 2, 3, 5};
  Error e;
  auto sealed = vault::seal(c, pin, dev, rng, it, &e);
  assert(sealed && e == Error::None);
  // Ciphertext must not contain the password or server in clear.
  std::string raw(sealed->begin(), sealed->end());
  assert(raw.find("ss\x01") == std::string::npos);
  assert(raw.find("101-004") == std::string::npos);
  auto back = vault::open(*sealed, pin, dev, &e);
  assert(back && e == Error::None && back->server == c.server &&
         back->account == c.account &&
         back->password.reveal() == c.password.reveal());
  // Same input seals differently each time (fresh salt and nonce).
  assert(*vault::seal(c, pin, dev, rng, it) != *sealed);
  assert(!vault::open(*sealed, wrong, dev, &e) &&
         e == Error::WrongKeyOrTampered);
  assert(!vault::open(*sealed, pin, other, &e) &&
         e == Error::WrongKeyOrTampered);
  assert(!vault::open(*sealed, pin, {}, &e) && e == Error::Crypto);
  // Every single-byte change is rejected, header included.
  for (std::size_t i = 0; i < sealed->size(); i++) {
    auto t = *sealed;
    t[i] ^= 0x40;
    assert(!vault::open(t, pin, dev, &e));
  }
  for (std::size_t n : {0u, 4u, 40u, 52u}) {
    vault::Bytes t(sealed->begin(), sealed->begin() + n);
    assert(!vault::open(t, pin, dev, &e) && e == Error::Format);
  }
  auto longer = *sealed;
  longer.push_back(0);
  assert(!vault::open(longer, pin, dev, &e) && e == Error::Format);
  // Refusals.
  assert(!vault::seal(c, Secret("12345"), dev, rng, it, &e) && e == Error::Weak);
  Credential blank = c;
  blank.password = Secret();
  assert(!vault::seal(blank, pin, dev, rng, it, &e) && e == Error::Weak);
  Credential noAccount = c;
  noAccount.account.clear();
  assert(!vault::seal(noAccount, pin, dev, rng, it, &e) && e == Error::Weak);
  // A 0.6 (VTV1) vault is refused as a format error, not opened.
  auto old = *sealed;
  old[3] = '1';
  assert(!vault::open(old, pin, dev, &e) && e == Error::Format);
  assert(!vault::seal(c, pin, dev, brokenRng, it, &e) && e == Error::Crypto);
  assert(!vault::seal(c, pin, dev, rng, 5, &e) && e == Error::Format);
  assert(!vault::seal(c, pin, {}, rng, it, &e) && e == Error::Crypto);
  // File round trip, atomic replace, erase.
  const char *path = "vaulttest.bin";
  assert(vault::save(path, *sealed) && vault::save(path, *sealed));
  auto loaded = vault::load(path);
  assert(loaded && *loaded == *sealed);
  assert(!std::fopen("vaulttest.bin.tmp", "rb"));
  assert(vault::erase(path) && !vault::load(path));
  // Throttle.
  vault::Throttle th;
  th.failed(0);
  th.failed(0);
  assert(th.allowed(0));
  th.failed(0);
  assert(!th.allowed(999) && th.allowed(1000));
  th.failed(1000);
  assert(th.waitMs(1000) == 2000);
  for (int i = 0; i < 20; i++)
    th.failed(0);
  assert(th.waitMs(0) == 300000);
  th.succeeded();
  assert(th.allowed(0));
  // Reconnect policy.
  Reconnect r(fixed);
  assert(!r.shouldAttempt(0, true));
  r.signIn(100);
  assert(!r.shouldAttempt(100, false) && r.shouldAttempt(100, true));
  seq = 0;
  r.attemptFailed(100); // base 2 s -> [1 s, 2 s]
  assert(r.nextAttemptMs() == 1100 && !r.shouldAttempt(1099, true));
  seq = 0xffffffff;
  r.attemptFailed(0); // base 4 s
  assert(r.nextAttemptMs() >= 2000 && r.nextAttemptMs() <= 4000);
  for (int i = 0; i < 30; i++)
    r.attemptFailed(0);
  assert(r.nextAttemptMs() >= 30000 && r.nextAttemptMs() <= 60000);
  r.connectedAt(0);
  assert(!r.shouldAttempt(1000000, true));
  r.dropped(40000); // stable -> reset
  assert(r.consecutiveFailures() == 0 && r.nextAttemptMs() <= 41000);
  r.connectedAt(50000);
  r.dropped(51000); // flapping -> back off
  assert(r.consecutiveFailures() == 1);
  r.rejected();
  assert(!r.shouldAttempt(10000000, true));
}
