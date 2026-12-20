#pragma once
// libcurl transport for the OANDA client. One handle per transport so the
// TLS connection is kept alive between requests (OANDA asks clients to reuse
// connections). Certificates are always verified against caFile.
#include "oanda.hpp"
#include "vault.hpp"
#include <string>
namespace vt {
class CurlTransport : public oanda::Transport {
  void *handle = nullptr;
  void *headers = nullptr;
  std::string baseUrl, ca;
  long timeoutMs;

public:
  // base: "https://api-fxpractice.oanda.com". Plain http is accepted only for
  // 127.0.0.1 (the local test server).
  CurlTransport(std::string base, const Secret &token, std::string caFile,
                long timeoutMs = 15000);
  CurlTransport(const CurlTransport &) = delete;
  CurlTransport &operator=(const CurlTransport &) = delete;
  ~CurlTransport() override;
  bool ready() const { return handle != nullptr; }
  oanda::Response send(const oanda::Request &r) override;
  static constexpr std::size_t maxBody = 4u << 20;
};
} // namespace vt
