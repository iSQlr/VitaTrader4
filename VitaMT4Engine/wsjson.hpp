#pragma once
// WebSocket client for JSON messages (cTrader Open API, port 5036), over
// libcurl's WebSocket support with verified TLS. One thread owns it.
#include <string>
namespace vt {
class Socket {
public:
  enum class Result { Waiting, Message, Closed, Failed };
  virtual ~Socket() = default;
  virtual bool send(const std::string &text) = 0;
  // Non-blocking: Waiting when nothing complete has arrived yet.
  virtual Result receive(std::string &out) = 0;
};
class WsJson : public Socket {
  void *handle = nullptr;
  std::string partial;

public:
  static constexpr std::size_t limit = 4u << 20; // a full symbol list is large
  WsJson() = default;
  WsJson(const WsJson &) = delete;
  WsJson &operator=(const WsJson &) = delete;
  ~WsJson() override { close(); }
  // url: wss://host:port. caFile verifies the server; required.
  bool open(const std::string &url, const std::string &caFile, std::string *why = nullptr);
  void close();
  bool ready() const { return handle != nullptr; }
  bool send(const std::string &text) override;
  Result receive(std::string &out) override;
};
} // namespace vt
