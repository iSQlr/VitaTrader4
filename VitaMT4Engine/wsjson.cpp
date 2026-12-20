#include "wsjson.hpp"
#include <curl/curl.h>
namespace vt {
void WsJson::close() {
  if (handle)
    curl_easy_cleanup(static_cast<CURL *>(handle));
  handle = nullptr;
  partial.clear();
}
bool WsJson::open(const std::string &url, const std::string &ca, std::string *why) {
  close();
  auto fail = [&](const char *m) {
    if (why)
      *why = m;
    close();
    return false;
  };
  if (url.compare(0, 6, "wss://") || ca.empty() || url.size() > 512 ||
      url.find_first_of("@?#\\ \r\n") != std::string::npos)
    return fail("bad URL");
  CURL *h = curl_easy_init();
  if (!h)
    return fail("no curl");
  handle = h;
  auto set = [&](CURLoption opt, auto value) { return curl_easy_setopt(h, opt, value) == CURLE_OK; };
  if (!set(CURLOPT_URL, url.c_str()) || !set(CURLOPT_PROXY, "") ||
      !set(CURLOPT_SSL_VERIFYPEER, 1L) || !set(CURLOPT_SSL_VERIFYHOST, 2L) ||
      !set(CURLOPT_CAINFO, ca.c_str()) || !set(CURLOPT_FOLLOWLOCATION, 0L) ||
      !set(CURLOPT_NOSIGNAL, 1L) || !set(CURLOPT_CONNECTTIMEOUT_MS, 10000L) ||
      !set(CURLOPT_CONNECT_ONLY, 2L))
    return fail("curl options");
  CURLcode rc = curl_easy_perform(h);
  if (rc != CURLE_OK) {
    if (why)
      *why = curl_easy_strerror(rc);
    close();
    return false;
  }
  long status = 0;
  if (curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK || status != 101)
    return fail("WebSocket upgrade refused");
  return true;
}
bool WsJson::send(const std::string &text) {
  if (!handle || text.empty() || text.size() > limit)
    return false;
  std::size_t sent = 0, off = 0;
  // Retries only the unsent remainder of this one frame; never resends.
  for (int spins = 0; off < text.size() && spins < 2000; spins++) {
    CURLcode rc = curl_ws_send(static_cast<CURL *>(handle), text.data() + off, text.size() - off,
                               &sent, 0, off ? CURLWS_TEXT | CURLWS_CONT : CURLWS_TEXT);
    if (rc == CURLE_AGAIN)
      continue;
    if (rc != CURLE_OK) {
      close();
      return false;
    }
    off += sent;
  }
  if (off != text.size()) {
    close();
    return false;
  }
  return true;
}
Socket::Result WsJson::receive(std::string &out) {
  out.clear();
  if (!handle)
    return Result::Closed;
  char chunk[16384];
  for (;;) {
    std::size_t got = 0;
    const curl_ws_frame *frame = nullptr;
    CURLcode rc = curl_ws_recv(static_cast<CURL *>(handle), chunk, sizeof chunk, &got, &frame);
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
    if (frame->flags & (CURLWS_PING | CURLWS_PONG))
      continue;
    if (partial.size() + got > limit) {
      close();
      return Result::Failed;
    }
    partial.append(chunk, got);
    if (frame->bytesleft > 0)
      continue; // the rest of this frame is already on its way
    if (frame->flags & CURLWS_CONT)
      return Result::Waiting; // a later fragment completes the message
    out.swap(partial);
    partial.clear();
    return Result::Message;
  }
}
} // namespace vt
