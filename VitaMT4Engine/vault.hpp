#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
namespace vt {
// A string whose bytes are wiped when it is destroyed or reassigned.
class Secret {
  std::string s;

public:
  Secret() = default;
  explicit Secret(std::string v) : s(std::move(v)) {}
  Secret(const Secret &o) : s(o.s) {}
  Secret &operator=(const Secret &o);
  ~Secret();
  const std::string &reveal() const { return s; }
  bool empty() const { return s.empty(); }
};
struct Credential {
  std::string server;  // broker environment ("practice" or "live")
  std::string account; // broker account ID, e.g. 101-004-1234567-001
  Secret password;     // API token
};
// Sealed file layout (all integers little-endian):
//   "VTV2" | u32 iterations | 16 salt | 12 nonce | u32 length | ciphertext | 16 tag
// Key = PBKDF2-HMAC-SHA256(passphrase, salt, iterations), 32 bytes.
// Cipher = AES-256-GCM; additional data = header bytes + device binding.
namespace vault {
using Bytes = std::vector<std::uint8_t>;
using Random = bool (*)(std::uint8_t *out, std::size_t n);
constexpr std::uint32_t defaultIterations = 120000;
constexpr std::size_t minPassphrase = 6;
enum class Error { None, Format, WrongKeyOrTampered, Crypto, Io, Weak };
// binding: a per-device value (e.g. the console's OpenPSID) so a copied vault
// does not open on another device. It is not secret.
std::optional<Bytes> seal(const Credential &c, const Secret &passphrase,
                          const Bytes &binding, Random random,
                          std::uint32_t iterations = defaultIterations,
                          Error *error = nullptr);
std::optional<Credential> open(const Bytes &sealed, const Secret &passphrase,
                               const Bytes &binding, Error *error = nullptr);
// Writes via a temporary file and rename so a crash never leaves half a vault.
bool save(const std::string &path, const Bytes &sealed);
std::optional<Bytes> load(const std::string &path);
bool erase(const std::string &path); // overwrite then remove
// In-memory unlock throttle: after 3 failures each attempt waits twice as
// long as the last, up to 5 minutes. Resets on success.
class Throttle {
  unsigned failures = 0;
  std::uint64_t notBefore = 0;

public:
  bool allowed(std::uint64_t nowMs) const { return nowMs >= notBefore; }
  std::uint64_t waitMs(std::uint64_t nowMs) const {
    return nowMs >= notBefore ? 0 : notBefore - nowMs;
  }
  void failed(std::uint64_t nowMs);
  void succeeded() { failures = 0, notBefore = 0; }
};
} // namespace vault
#ifndef HOST_TEST
bool vitaRandom(std::uint8_t *out, std::size_t n);
vault::Bytes vitaBinding();
#endif
} // namespace vt
