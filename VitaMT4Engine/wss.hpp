#pragma once
#include <cstdint>
#include <curl/curl.h>
#include <string>
#include <vector>
namespace vt {
// One worker owns this connection. No credential storage or automatic retries.
class Channel {
  CURL *handle = nullptr;
  std::vector<uint8_t> partial;

public:
  using Bytes = std::vector<uint8_t>;
  enum class Result { Waiting, Message, Closed, Invalid, Failed };
  static constexpr size_t limit = 256 * 1024;
  Channel() = default;
  Channel(const Channel &) = delete;
  Channel &operator=(const Channel &) = delete;
  ~Channel() { close(); }
  void close();
  bool open(const std::string &url, const std::string &ca);
  bool send(const Bytes &data);
  Result receive(Bytes &out);
};
} // namespace vt
