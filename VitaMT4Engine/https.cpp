#include "https.hpp"
#include <cstring>
#include <curl/curl.h>
namespace vt {
namespace {
struct Sink {
  std::string *out;
  bool overflow = false;
};
size_t collect(char *p, size_t size, size_t n, void *user) {
  auto *s = static_cast<Sink *>(user);
  size_t bytes = size * n;
  if (s->out->size() + bytes > CurlTransport::maxBody) {
    s->overflow = true;
    return 0; // aborts the transfer
  }
  s->out->append(p, bytes);
  return bytes;
}
bool allowedBase(const std::string &b) {
  if (b.compare(0, 8, "https://") == 0)
    return b.find_first_of(" \r\n/?#@", 8) == std::string::npos;
  return b.compare(0, 17, "http://127.0.0.1:") == 0 &&
         b.find_first_not_of("0123456789", 17) == std::string::npos &&
         b.size() > 17;
}
} // namespace

CurlTransport::CurlTransport(std::string base, const Secret &token,
                             std::string caFile, long timeout)
    : baseUrl(std::move(base)), ca(std::move(caFile)), timeoutMs(timeout) {
  bool tls = baseUrl.compare(0, 8, "https://") == 0;
  if (!allowedBase(baseUrl) || token.empty() ||
      token.reveal().find_first_of("\r\n") != std::string::npos ||
      (tls && ca.empty()))
    return;
  CURL *h = curl_easy_init();
  if (!h)
    return;
  std::string auth = "Authorization: Bearer " + token.reveal();
  curl_slist *list = curl_slist_append(nullptr, auth.c_str());
  std::fill(auth.begin(), auth.end(), '\0');
  for (const char *line : {"Content-Type: application/json",
                           "Accept-Datetime-Format: UNIX", "Accept: application/json"})
    if (list)
      list = curl_slist_append(list, line);
  if (!list) {
    curl_easy_cleanup(h);
    return;
  }
  bool ok = curl_easy_setopt(h, CURLOPT_HTTPHEADER, list) == CURLE_OK &&
            curl_easy_setopt(h, CURLOPT_PROXY, "") == CURLE_OK &&
            curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 0L) == CURLE_OK &&
            curl_easy_setopt(h, CURLOPT_NOSIGNAL, 1L) == CURLE_OK &&
            curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT_MS, 10000L) == CURLE_OK &&
            curl_easy_setopt(h, CURLOPT_TIMEOUT_MS, timeoutMs) == CURLE_OK &&
            curl_easy_setopt(h, CURLOPT_USERAGENT, "VitaTrader4/0.95") == CURLE_OK &&
            curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, collect) == CURLE_OK;
#if LIBCURL_VERSION_NUM >= 0x075500
  ok = ok && curl_easy_setopt(h, CURLOPT_PROTOCOLS_STR,
                              tls ? "https" : "http") == CURLE_OK;
#else
  ok = ok && curl_easy_setopt(h, CURLOPT_PROTOCOLS,
                              tls ? CURLPROTO_HTTPS : CURLPROTO_HTTP) == CURLE_OK;
#endif
  if (tls)
    ok = ok && curl_easy_setopt(h, CURLOPT_SSL_VERIFYPEER, 1L) == CURLE_OK &&
         curl_easy_setopt(h, CURLOPT_SSL_VERIFYHOST, 2L) == CURLE_OK &&
         curl_easy_setopt(h, CURLOPT_CAINFO, ca.c_str()) == CURLE_OK;
  if (!ok) {
    curl_slist_free_all(list);
    curl_easy_cleanup(h);
    return;
  }
  handle = h;
  headers = list;
}

CurlTransport::~CurlTransport() {
  if (handle)
    curl_easy_cleanup(static_cast<CURL *>(handle));
  if (headers) {
    // Wipe the Authorization line before handing the list back.
    for (auto *l = static_cast<curl_slist *>(headers); l; l = l->next)
      std::memset(l->data, 0, std::strlen(l->data));
    curl_slist_free_all(static_cast<curl_slist *>(headers));
  }
}

oanda::Response CurlTransport::send(const oanda::Request &r) {
  oanda::Response out;
  CURL *h = static_cast<CURL *>(handle);
  if (!h) {
    out.transportError = "HTTPS client unavailable";
    return out;
  }
  if (r.path.empty() || r.path[0] != '/' ||
      r.path.find_first_of(" \r\n#") != std::string::npos) {
    out.transportError = "Bad request path";
    return out;
  }
  std::string url = baseUrl + r.path;
  Sink sink{&out.body};
  curl_easy_setopt(h, CURLOPT_URL, url.c_str());
  curl_easy_setopt(h, CURLOPT_WRITEDATA, &sink);
  if (r.method == "GET") {
    curl_easy_setopt(h, CURLOPT_HTTPGET, 1L);
    curl_easy_setopt(h, CURLOPT_CUSTOMREQUEST, nullptr);
  } else if (r.method == "POST" || r.method == "PUT") {
    curl_easy_setopt(h, CURLOPT_POST, 1L);
    curl_easy_setopt(h, CURLOPT_POSTFIELDS, r.body.c_str());
    curl_easy_setopt(h, CURLOPT_POSTFIELDSIZE, long(r.body.size()));
    curl_easy_setopt(h, CURLOPT_CUSTOMREQUEST,
                     r.method == "PUT" ? "PUT" : nullptr);
  } else {
    out.transportError = "Unsupported method";
    return out;
  }
  CURLcode rc = curl_easy_perform(h);
  // Drop the body pointer so a later GET never resends it.
  curl_easy_setopt(h, CURLOPT_POSTFIELDS, nullptr);
  curl_easy_setopt(h, CURLOPT_POSTFIELDSIZE, -1L);
  if (rc != CURLE_OK) {
    out.body.clear();
    out.transportError = sink.overflow ? "Reply too large" : curl_easy_strerror(rc);
    return out;
  }
  curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &out.status);
  return out;
}
} // namespace vt
