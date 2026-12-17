#pragma once
#include <cstdint>
namespace vt {
// Decides when to try reconnecting. It never resends orders: after a drop the
// provider must re-authenticate and Session::reconcile any outstanding request.
// Delay = random in [base/2, base] where base = 1 s doubled per consecutive
// failure up to 60 s. A connection that stays up 30 s resets the count.
// Attempts pause while Wi-Fi is down and after the user signs out.
class Reconnect {
public:
  using Random = std::uint32_t (*)(); // uniform 32-bit value
  static constexpr std::uint64_t firstMs = 1000, capMs = 60000,
                                 stableMs = 30000;

private:
  Random random;
  unsigned failures = 0;
  std::uint64_t due = 0, upSince = 0;
  bool connected = false, wanted = false;

  void schedule(std::uint64_t now) {
    std::uint64_t base = firstMs;
    for (unsigned i = 0; i < failures && base < capMs; i++)
      base *= 2;
    if (base > capMs)
      base = capMs;
    due = now + base / 2 + random() % (base / 2 + 1);
  }

public:
  explicit Reconnect(Random r) : random(r) {}
  void signIn(std::uint64_t now) { // user asked to connect
    wanted = true, failures = 0, due = now;
  }
  void signOut() { wanted = false, connected = false; }
  // Ask each frame. True means start one connection attempt now.
  bool shouldAttempt(std::uint64_t now, bool linkUp) const {
    return wanted && !connected && linkUp && now >= due;
  }
  void attemptFailed(std::uint64_t now) {
    failures++;
    schedule(now);
  }
  void connectedAt(std::uint64_t now) { connected = true, upSince = now; }
  void dropped(std::uint64_t now) {
    if (!connected)
      return;
    connected = false;
    if (now - upSince >= stableMs)
      failures = 0;
    else
      failures++;
    schedule(now);
  }
  // Auth rejected (wrong password, disabled account): retrying cannot help.
  void rejected() { signOut(); }
  unsigned consecutiveFailures() const { return failures; }
  std::uint64_t nextAttemptMs() const { return due; }
  bool isConnected() const { return connected; }
};
} // namespace vt
