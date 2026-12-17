#pragma once
#include <openssl/ssl.h>
#include <string>
namespace vt {
// Caller supplies a connected socket with bounded timeouts and owns its
// lifetime.
class Tls {
  SSL_CTX *ctx = nullptr;
  SSL *ssl = nullptr;
  void reset();

public:
  Tls() = default;
  Tls(const Tls &) = delete;
  Tls &operator=(const Tls &) = delete;
  ~Tls() { reset(); }
  bool connect(int fd, const std::string &dns, const char *caFile);
  int read(void *out, int cap);
  int write(const void *bytes, int length);
};
} // namespace vt
