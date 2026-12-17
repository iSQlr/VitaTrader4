#pragma once
#include <string>
namespace vt {
// Brings up the Vita network stack (SceSysmodule NET, SceNet, SceNetCtl) and
// libcurl, in that order, and tears it down in reverse. Calls go through
// NetPlatform so the ordering and error handling can be tested on a host.
struct NetPlatform {
  int (*loadModule)();      // sceSysmoduleLoadModule(SCE_SYSMODULE_NET)
  void (*unloadModule)();
  int (*netInit)();         // sceNetInit with a static pool; <0 is an error
  bool (*netAlreadyUp)();   // sceNetShowNetstat != SCE_NET_ERROR_ENOTINIT
  void (*netTerm)();
  int (*ctlInit)();
  void (*ctlTerm)();
  int (*inetState)(int *state); // sceNetCtlInetGetState
  int (*ipAddress)(char *out, int size);
  int (*curlInit)();        // curl_global_init(CURL_GLOBAL_ALL); 0 is success
  void (*curlTerm)();
};
enum class Link { Down, Connecting, Up };
class Net {
  const NetPlatform &p;
  int stage = 0; // 1 module, 2 net (owned), 3 net, 4 ctl, 5 curl
  bool ownsNet = false;
  int error_ = 0;
  const char *failed_ = nullptr;

public:
  explicit Net(const NetPlatform &platform) : p(platform) {}
  Net(const Net &) = delete;
  Net &operator=(const Net &) = delete;
  ~Net() { shutdown(); }
  bool start(); // idempotent; on failure unwinds what it started
  void shutdown();
  bool ready() const { return stage == 5; }
  Link link() const;           // Wi-Fi association state from SceNetCtl
  std::string address() const; // empty unless Up
  int error() const { return error_; }
  const char *failedStep() const { return failed_; }
};
#ifndef HOST_TEST
const NetPlatform &vitaPlatform();
#endif
} // namespace vt
