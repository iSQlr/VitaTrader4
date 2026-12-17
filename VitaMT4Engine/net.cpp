#include "net.hpp"
#ifndef HOST_TEST
#include <curl/curl.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/sysmodule.h>
#include <cstring>
#endif
namespace vt {
bool Net::start() {
  if (ready())
    return true;
  auto fail = [&](const char *step, int code) {
    failed_ = step;
    error_ = code;
    shutdown();
    return false;
  };
  failed_ = nullptr;
  error_ = 0;
  if (int r = p.loadModule(); r < 0)
    return fail("sysmodule", r);
  stage = 1;
  if (p.netAlreadyUp())
    ownsNet = false;
  else if (int r = p.netInit(); r < 0)
    return fail("sceNetInit", r);
  else
    ownsNet = true;
  stage = 3;
  if (int r = p.ctlInit(); r < 0)
    return fail("sceNetCtlInit", r);
  stage = 4;
  if (int r = p.curlInit(); r != 0)
    return fail("curl_global_init", r);
  stage = 5;
  return true;
}
void Net::shutdown() {
  if (stage >= 5)
    p.curlTerm();
  if (stage >= 4)
    p.ctlTerm();
  if (stage >= 3 && ownsNet)
    p.netTerm();
  if (stage >= 1)
    p.unloadModule();
  stage = 0;
  ownsNet = false;
}
Link Net::link() const {
  int s = 0;
  if (!ready() || p.inetState(&s) < 0)
    return Link::Down;
  return s == 3 ? Link::Up : s == 0 ? Link::Down : Link::Connecting;
}
std::string Net::address() const {
  char ip[16] = {};
  if (link() != Link::Up || p.ipAddress(ip, sizeof ip) < 0)
    return {};
  ip[sizeof ip - 1] = 0;
  return ip;
}
#ifndef HOST_TEST
namespace {
constexpr int poolSize = 1024 * 1024;
alignas(64) unsigned char pool[poolSize];
constexpr int notInit = int(0x80410175); // SCE_NET_ERROR_ENOTINIT
const NetPlatform platform{
    [] { return sceSysmoduleLoadModule(SCE_SYSMODULE_NET); },
    [] { sceSysmoduleUnloadModule(SCE_SYSMODULE_NET); },
    [] {
      SceNetInitParam param{pool, poolSize, 0};
      return sceNetInit(&param);
    },
    [] { return sceNetShowNetstat() != notInit; },
    [] { sceNetTerm(); },
    [] { return sceNetCtlInit(); },
    [] { sceNetCtlTerm(); },
    [](int *state) { return sceNetCtlInetGetState(state); },
    [](char *out, int size) {
      SceNetCtlInfo info{};
      int r = sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_IP_ADDRESS, &info);
      if (r >= 0)
        std::strncpy(out, info.ip_address, size - 1);
      return r;
    },
    [] { return int(curl_global_init(CURL_GLOBAL_ALL)); },
    [] { curl_global_cleanup(); },
};
} // namespace
const NetPlatform &vitaPlatform() { return platform; }
#endif
} // namespace vt
