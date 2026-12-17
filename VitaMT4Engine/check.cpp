#include "session.hpp"
#include "tls.hpp"
#include <cassert>
#include <csignal>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
using namespace vt;
void testTLS(const char *dns, const char *ca, bool expect) {
  int f[2];
  assert(socketpair(AF_UNIX, SOCK_STREAM, 0, f) == 0);
  std::thread server([&] {
    auto ctx = SSL_CTX_new(TLS_server_method());
    assert(ctx);
    assert(SSL_CTX_use_certificate_file(ctx, "test.pem", SSL_FILETYPE_PEM) ==
           1);
    assert(SSL_CTX_use_PrivateKey_file(ctx, "key.pem", SSL_FILETYPE_PEM) == 1);
    auto s = SSL_new(ctx);
    assert(SSL_set_fd(s, f[1]) == 1);
    if (SSL_accept(s) == 1) {
      char c = 0;
      assert(SSL_read(s, &c, 1) == 1 && c == 'X');
      assert(SSL_write(s, "Y", 1) == 1);
    }
    SSL_free(s);
    SSL_CTX_free(ctx);
    close(f[1]);
  });
  Tls client;
  assert(client.connect(f[0], dns, ca) == expect);
  char c = 0;
  if (expect) {
    assert(client.write("X", 1) == 1 && client.read(&c, 1) == 1 && c == 'Y');
  } else
    assert(client.write("X", 1) == -1);
  close(f[0]);
  server.join();
}
#include "wss.hpp"
void checkChannel(const std::string &port) {
  using C = vt::Channel;
  C c;
  C::Bytes msg;
  auto url = "wss://127.0.0.1:" + port + "/";
  assert(!c.open("ws://127.0.0.1", "test.pem"));
  assert(!c.open(url + "?password=unsupported", "test.pem"));
  assert(!c.open(url, "other.pem"));
  assert(c.open(url, "test.pem"));
  assert(c.send({'f', 'i', 'x', 't', 'u', 'r', 'e'}));
  auto next = [&] {
    for (int i = 0; i < 3000; i++) {
      auto rc = c.receive(msg);
      if (rc != C::Result::Waiting)
        return rc;
      usleep(1000);
    }
    return C::Result::Failed;
  };
  auto expected = C::Bytes(9000, 'x');
  expected.insert(expected.end(), 20, 'y');
  assert(next() == C::Result::Message && msg == expected);
  assert(next() == C::Result::Invalid && msg.empty());
  assert(!c.send({1}));
}
int main(int argc, char **argv) {
  assert(argc == 2);
  assert(curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK);
  signal(SIGPIPE, SIG_IGN);
  checkChannel(argv[1]);
  curl_global_cleanup();
  signal(SIGPIPE, SIG_IGN);
  testTLS("fixture.invalid", "test.pem", true);
  testTLS("other.invalid", "test.pem", false);
  testTLS("fixture.invalid", "other.pem", false);
  Session s({"Fixture", "EURUSD", 1});
  Snapshot snap{1,     "Fixture", "USD",
                10000, 9999,      {{2, "EURUSD", 10, 110, true}}};
  assert(!s.authenticated("Wrong", 1) && !s.authenticated("Fixture", 2));
  auto g = s.authenticated("Fixture", 1);
  assert(g && s.sync(g, snap));
  assert(s.history(g, {{1, 10, 12, 9, 11}}));
  assert(!s.history(g, {{2, 10, 8, 9, 11}}) && s.history().front().utc == 1);
  assert(!s.update(g, {110, 109, 1, 3}, 3));
  assert(s.update(g, {110, 112, 1, 3}, 3) && !s.update(g, {110, 112, 1, 3}, 3));
  Request r{1, 0, Action::Buy, 10, 100, 120};
  assert(!s.reserve(g, r, 3004) && s.reserve(g, r, 3) && !s.reserve(g, r, 3));
  s.disconnect();
  assert(!s.account() && !s.fresh(3) && s.pending());
  auto h = s.authenticated("Fixture", 1);
  assert(h != g && s.sync(h, snap));
  assert(!s.reconcile(g, 1, snap) && !s.reconcile(h, 2, snap) &&
         s.reconcile(h, 1, snap));
  assert(!s.update(g, {110, 112, 1, 4}, 4) && s.update(h, {110, 112, 1, 4}, 4));
  assert(!s.reserve(h, r, 4));
  assert(!s.reserve(h, {2, 2, Action::Close, 10, 0, 0}, 4));
  assert(s.reserve(h, {2, 2, Action::Cancel, 10, 0, 0}, 4));
}
