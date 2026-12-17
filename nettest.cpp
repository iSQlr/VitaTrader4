#include "VitaMT4Engine/net.hpp"
#include <cassert>
#include <cstring>
#include <string>
static std::string calls;
static int failAt = 0, state = 3;
static bool preexisting = false;
static int step(const char *name, int id) {
  calls += name;
  calls += ' ';
  return failAt == id ? -id : 0;
}
static const vt::NetPlatform fake{
    [] { return step("load", 1); },
    [] { calls += "unload "; },
    [] { return step("net", 2); },
    [] { return preexisting; },
    [] { calls += "netterm "; },
    [] { return step("ctl", 3); },
    [] { calls += "ctlterm "; },
    [](int *s) {
      *s = state;
      return 0;
    },
    [](char *out, int) {
      std::strcpy(out, "192.168.1.20");
      return 0;
    },
    [] { return step("curl", 4) ? 1 : 0; },
    [] { calls += "curlterm "; },
};
int main() {
  {
    vt::Net n(fake);
    assert(n.link() == vt::Link::Down && n.address().empty());
    assert(n.start() && n.ready() && n.start());
    assert(calls == "load net ctl curl ");
    assert(n.link() == vt::Link::Up && n.address() == "192.168.1.20");
    state = 1;
    assert(n.link() == vt::Link::Connecting && n.address().empty());
    state = 0;
    assert(n.link() == vt::Link::Down);
    state = 3;
    calls.clear();
  }
  assert(calls == "curlterm ctlterm netterm unload ");
  for (int f = 1; f <= 4; f++) {
    calls.clear();
    failAt = f;
    vt::Net n(fake);
    assert(!n.start() && !n.ready() && n.failedStep());
    const char *expect[] = {"", "load ", "load net unload ",
                            "load net ctl netterm unload ",
                            "load net ctl curl ctlterm netterm unload "};
    assert(calls == expect[f]);
  }
  failAt = 0;
  preexisting = true;
  calls.clear();
  {
    vt::Net n(fake);
    assert(n.start());
  }
  assert(calls == "load ctl curl curlterm ctlterm unload ");
}
