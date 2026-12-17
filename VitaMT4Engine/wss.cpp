#include "wss.hpp"
#include <openssl/crypto.h>
namespace vt {
static void wipe(Channel::Bytes &data) {
  if (!data.empty())
    OPENSSL_cleanse(data.data(), data.size());
  data.clear();
}
void Channel::close() {
  wipe(partial);
  if (handle)
    curl_easy_cleanup(handle);
  handle = nullptr;
}
bool Channel::open(const std::string &url, const std::string &ca) {
  close();
  if (url.compare(0, 6, "wss://") || ca.empty() ||
      ca.find('\0') != std::string::npos || url.size() > 2048 ||
      url.find_first_of("@?#\\") != std::string::npos)
    return false;
  for (unsigned char c : url)
    if (c < 33 || c >= 127)
      return false;
  handle = curl_easy_init();
  if (!handle)
    return false;
  auto set = [&](CURLoption opt, auto value) {
    return curl_easy_setopt(handle, opt, value) == CURLE_OK;
  };
  if (!set(CURLOPT_URL, url.c_str()) || !set(CURLOPT_PROTOCOLS_STR, "wss") ||
      !set(CURLOPT_PROXY, "") || !set(CURLOPT_SSL_VERIFYPEER, 1L) ||
      !set(CURLOPT_SSL_VERIFYHOST, 2L) || !set(CURLOPT_CAINFO, ca.c_str()) ||
      !set(CURLOPT_SSLVERSION, long(CURL_SSLVERSION_TLSv1_2)) ||
      !set(CURLOPT_FOLLOWLOCATION, 0L) || !set(CURLOPT_NOSIGNAL, 1L) ||
      !set(CURLOPT_CONNECTTIMEOUT_MS, 6000L) ||
      !set(CURLOPT_TIMEOUT_MS, 10000L) || !set(CURLOPT_CONNECT_ONLY, 2L) ||
      curl_easy_perform(handle) != CURLE_OK) {
    close();
    return false;
  }
  long status = 0;
  if (curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK ||
      status != 101) {
    close();
    return false;
  }
  return true;
}
bool Channel::send(const Bytes &data) {
  if (!handle || data.empty() || data.size() > limit)
    return false;
  size_t sent = 0;
  // An incomplete write leaves execution uncertain. Never replay here.
  if (curl_ws_send(handle, data.data(), data.size(), &sent, 0, CURLWS_BINARY) !=
          CURLE_OK ||
      sent != data.size()) {
    close();
    return false;
  }
  return true;
}
Channel::Result Channel::receive(Bytes &out) {
  wipe(out);
  if (!handle)
    return Result::Closed;
  uint8_t chunk[4096];
  size_t got = 0;
  const curl_ws_frame *frame = nullptr;
  auto rc = curl_ws_recv(handle, chunk, sizeof chunk, &got, &frame);
  if (rc == CURLE_AGAIN)
    return Result::Waiting;
  if (rc != CURLE_OK || !frame) {
    close();
    return Result::Failed;
  }
  if (frame->flags & CURLWS_CLOSE) {
    close();
    return Result::Closed;
  }
  if (frame->flags & (CURLWS_PONG | CURLWS_PING))
    return Result::Waiting;
  if ((frame->flags & CURLWS_TEXT) || frame->bytesleft < 0 ||
      got > limit - partial.size() ||
      uint64_t(frame->bytesleft) > limit - partial.size() - got) {
    close();
    return Result::Invalid;
  }
  partial.insert(partial.end(), chunk, chunk + got);
  if (frame->bytesleft || (frame->flags & CURLWS_CONT))
    return Result::Waiting;
  partial.swap(out);
  return Result::Message;
}
} // namespace vt
