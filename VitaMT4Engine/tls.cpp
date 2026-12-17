#include "tls.hpp"
#include <openssl/x509v3.h>
namespace vt {
void Tls::reset() {
  SSL_free(ssl);
  SSL_CTX_free(ctx);
  ssl = nullptr;
  ctx = nullptr;
}
bool Tls::connect(int fd, const std::string &dns, const char *caFile) {
  reset();
  if (fd < 0 || !caFile || dns.empty() || dns.size() > 253 ||
      dns.find_first_not_of(
          "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") !=
          std::string::npos)
    return false;
  ctx = SSL_CTX_new(TLS_client_method());
  if (!ctx || SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION) != 1 ||
      SSL_CTX_load_verify_locations(ctx, caFile, nullptr) != 1)
    return false;
  SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, nullptr);
  ssl = SSL_new(ctx);
  if (!ssl)
    return false;
  SSL_set_hostflags(ssl, X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
  if (SSL_set_fd(ssl, fd) != 1 ||
      SSL_set_tlsext_host_name(ssl, dns.c_str()) != 1 ||
      SSL_set1_host(ssl, dns.c_str()) != 1 || SSL_connect(ssl) != 1 ||
      SSL_get_verify_result(ssl) != X509_V_OK) {
    reset();
    return false;
  }
  return true;
}
int Tls::read(void *out, int n) {
  if (!ssl || !out || n <= 0)
    return -1;
  int rc = SSL_read(ssl, out, n);
  if (rc <= 0)
    reset();
  return rc;
}
int Tls::write(const void *p, int n) {
  if (!ssl || !p || n <= 0)
    return -1;
  int rc = SSL_write(ssl, p, n);
  if (rc <= 0)
    reset();
  return rc;
}
} // namespace vt
