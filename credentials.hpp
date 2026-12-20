#pragma once
// Broker credential form backed by the encrypted vault (VitaMT4Engine/vault).
// No broker connection exists, so credentials are only stored and unlocked:
// nothing is ever sent.
#include "VitaMT4Engine/vault.hpp"
#include <cstdint>
#include <string>
namespace creds {
enum Field { Server, Login, Password, Passphrase, Save, Unlock, Forget, Count };
inline const char *fieldNames[] = {"Server",     "Login",           "Password",
                                   "Passphrase", "Save to vault",   "Unlock vault",
                                   "Forget saved credentials"};
struct Screen {
  std::string server, login;
  vt::Secret password, passphrase;
  int field = 0;
  bool stored = false, unlocked = false, confirmForget = false;
  const char *message = "";
  vt::vault::Throttle throttle;
  enum Work { Idle, Saving, Unlocking } work = Idle;
};
inline bool printable(const std::string &s) {
  for (unsigned char c : s)
    if (c < 32 || c == 127)
      return false;
  return true;
}
// Returns an error message, or nullptr when the form can be saved.
inline const char *saveProblem(const Screen &s) {
  if (s.server.empty() || s.server.size() > 64 || !printable(s.server))
    return "Enter the exact server name (up to 64 characters)";
  if (s.login.empty() || s.login.size() > 19 ||
      s.login.find_first_not_of("0123456789") != std::string::npos ||
      std::stoull(s.login) == 0)
    return "Login must be the account number (digits only)";
  if (s.password.empty() || s.password.reveal().size() > 128)
    return "Enter the account password";
  if (s.passphrase.reveal().size() < vt::vault::minPassphrase ||
      s.passphrase.reveal().size() > 128)
    return "Passphrase must be at least 6 characters";
  return nullptr;
}
// Accepts text from the keyboard for a field. Returns false if rejected.
inline bool enter(Screen &s, int field, const std::string &text) {
  s.message = "";
  s.confirmForget = false;
  switch (field) {
  case Server:
    s.server = text.substr(0, 64);
    return true;
  case Login:
    if (text.find_first_not_of("0123456789") != std::string::npos) {
      s.message = "Login must be digits only";
      return false;
    }
    s.login = text.substr(0, 19);
    return true;
  case Password:
    s.password = vt::Secret(text);
    return true;
  case Passphrase:
    s.passphrase = vt::Secret(text);
    return true;
  }
  return false;
}
struct Env {
  std::string path;
  vt::vault::Bytes binding;
  vt::vault::Random random;
  std::uint32_t iterations = vt::vault::defaultIterations;
};
// Runs queued work. Called a frame after it is queued so "Working" shows.
inline void perform(Screen &s, const Env &env, std::uint64_t nowMs) {
  using vt::vault::Error;
  auto work = s.work;
  s.work = Screen::Idle;
  Error e = Error::None;
  if (work == Screen::Saving) {
    if (auto problem = saveProblem(s)) {
      s.message = problem;
      return;
    }
    vt::Credential c;
    c.server = s.server;
    c.login = std::stoull(s.login);
    c.password = s.password;
    auto sealed = vt::vault::seal(c, s.passphrase, env.binding, env.random,
                                  env.iterations, &e);
    if (!sealed || !vt::vault::save(env.path, *sealed)) {
      s.message = e == Error::Crypto ? "Could not encrypt: device key unavailable"
                                     : "Could not write the vault file";
      return;
    }
    s.stored = true;
    s.unlocked = false;
    // Keep nothing secret in memory once it is sealed.
    s.password = vt::Secret();
    s.passphrase = vt::Secret();
    s.message = "Saved and encrypted. Password and passphrase cleared from memory.";
  } else if (work == Screen::Unlocking) {
    if (!s.throttle.allowed(nowMs)) {
      s.message = "Too many attempts. Wait, then try again.";
      return;
    }
    auto sealed = vt::vault::load(env.path);
    if (!sealed) {
      s.stored = false;
      s.message = "No saved credentials";
      return;
    }
    auto c = vt::vault::open(*sealed, s.passphrase, env.binding, &e);
    s.passphrase = vt::Secret();
    if (!c) {
      s.throttle.failed(nowMs);
      s.message = e == Error::WrongKeyOrTampered
                      ? "Wrong passphrase, or this vault is from another Vita"
                      : "Vault file is damaged";
      return;
    }
    s.throttle.succeeded();
    s.server = c->server;
    s.login = std::to_string(c->login);
    s.password = c->password;
    s.unlocked = true;
    s.message = "Unlocked. No broker connection exists, so nothing is sent.";
  }
}
inline void forget(Screen &s, const std::string &path) {
  vt::vault::erase(path);
  s = Screen{};
  s.message = "Saved credentials erased";
}
} // namespace creds
