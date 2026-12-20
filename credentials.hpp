#pragma once
// OANDA sign-in form backed by the encrypted vault (VitaMT4Engine/vault).
// The API token is kept in memory only while needed; the vault stores the
// environment, account ID and token sealed with the user's passphrase.
#include "VitaMT4Engine/vault.hpp"
#include <cstdint>
#include <cstdio>
#include <string>
namespace creds {
enum Field {
  Environment,
  Account,
  Token,
  Import,
  Passphrase,
  SignIn,
  Save,
  Unlock,
  Forget,
  Count
};
inline const char *fieldNames[] = {
    "Environment", "Account ID",    "API token",    "Import token file",
    "Passphrase",  "Sign in",       "Save to vault", "Unlock vault",
    "Forget saved sign-in"};
struct Screen {
  bool live = false;   // fxTrade instead of fxPractice
  std::string account; // empty: use the token's first account
  vt::Secret token, passphrase;
  int field = 0;
  bool stored = false, unlocked = false, confirmForget = false;
  std::string message;
  vt::vault::Throttle throttle;
  enum Work { Idle, Saving, Unlocking, Importing } work = Idle;
};
// OANDA account IDs look like 101-004-1234567-001.
inline bool validAccount(const std::string &s) {
  if (s.empty() || s.size() > 32)
    return false;
  for (char c : s)
    if (!((c >= '0' && c <= '9') || c == '-'))
      return false;
  return true;
}
// Personal access tokens are hex with a dash; accept the URL-safe set so a
// future format still works, but nothing that could break a header.
inline bool validToken(const std::string &s) {
  if (s.size() < 16 || s.size() > 256)
    return false;
  for (char c : s)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
          (c >= 'A' && c <= 'Z') || c == '-' || c == '_' || c == '.'))
      return false;
  return true;
}
inline const char *signInProblem(const Screen &s) {
  if (!validToken(s.token.reveal()))
    return "Enter or import the API token first";
  if (!s.account.empty() && !validAccount(s.account))
    return "Account ID is digits and dashes, e.g. 101-004-1234567-001";
  return nullptr;
}
// Returns an error message, or nullptr when the form can be saved.
inline const char *saveProblem(const Screen &s) {
  if (auto p = signInProblem(s))
    return p;
  if (s.account.empty())
    return "Sign in once (or enter the account ID) before saving";
  if (s.passphrase.reveal().size() < vt::vault::minPassphrase ||
      s.passphrase.reveal().size() > 128)
    return "Passphrase must be at least 6 characters";
  return nullptr;
}
// Accepts text from the keyboard for a field. Returns false if rejected.
inline bool enter(Screen &s, int field, const std::string &text) {
  s.message.clear();
  s.confirmForget = false;
  switch (field) {
  case Account:
    if (!text.empty() && !validAccount(text)) {
      s.message = "Account ID is digits and dashes, e.g. 101-004-1234567-001";
      return false;
    }
    s.account = text;
    return true;
  case Token: {
    std::string t = text;
    while (!t.empty() && (t.back() == ' ' || t.back() == '\n' || t.back() == '\r'))
      t.pop_back();
    bool ok = validToken(t);
    if (ok)
      s.token = vt::Secret(t);
    else
      s.message = "That doesn't look like an OANDA API token";
    std::fill(t.begin(), t.end(), '\0');
    return ok;
  }
  case Passphrase:
    s.passphrase = vt::Secret(text);
    return true;
  }
  return false;
}
struct Env {
  std::string path;      // sealed vault
  std::string tokenPath; // plaintext token dropped over FTP, deleted on import
  vt::vault::Bytes binding;
  vt::vault::Random random;
  std::uint32_t iterations = vt::vault::defaultIterations;
};
// Reads at most 1 KiB; the first line is the token.
inline bool readTokenFile(const std::string &path, std::string &out) {
  FILE *f = std::fopen(path.c_str(), "rb");
  if (!f)
    return false;
  char buf[1025];
  std::size_t n = std::fread(buf, 1, 1024, f);
  std::fclose(f);
  out.assign(buf, n);
  std::fill(buf, buf + sizeof buf, '\0');
  auto end = out.find_first_of("\r\n");
  if (end != std::string::npos)
    out.resize(end);
  while (!out.empty() && (out.back() == ' ' || out.back() == '\t'))
    out.pop_back();
  std::size_t start = out.find_first_not_of(" \t\xef\xbb\xbf");
  out.erase(0, start == std::string::npos ? out.size() : start);
  return true;
}
// Runs queued work. Called a frame after it is queued so "Working" shows.
inline void perform(Screen &s, const Env &env, std::uint64_t nowMs) {
  using vt::vault::Error;
  auto work = s.work;
  s.work = Screen::Idle;
  Error e = Error::None;
  if (work == Screen::Importing) {
    std::string t;
    if (!readTokenFile(env.tokenPath, t)) {
      s.message = "No token file. Copy it to ux0:data/VTRD00001/token.txt";
      return;
    }
    bool ok = validToken(t);
    std::fill(t.begin(), t.end(), '\0');
    if (ok) {
      readTokenFile(env.tokenPath, t);
      s.token = vt::Secret(t);
      std::fill(t.begin(), t.end(), '\0');
    }
    // The plaintext copy goes either way.
    vt::vault::erase(env.tokenPath);
    s.message = ok ? "Token imported and the file deleted. Save it to the vault."
                   : "token.txt held no valid token; the file was deleted.";
  } else if (work == Screen::Saving) {
    if (auto problem = saveProblem(s)) {
      s.message = problem;
      return;
    }
    vt::Credential c;
    c.server = s.live ? "live" : "practice";
    c.account = s.account;
    c.password = s.token;
    auto sealed = vt::vault::seal(c, s.passphrase, env.binding, env.random,
                                  env.iterations, &e);
    if (!sealed || !vt::vault::save(env.path, *sealed)) {
      s.message = e == Error::Crypto ? "Could not encrypt: device key unavailable"
                                     : "Could not write the vault file";
      return;
    }
    s.stored = true;
    s.passphrase = vt::Secret();
    s.message = "Saved and encrypted. Next time: Passphrase, then Unlock.";
  } else if (work == Screen::Unlocking) {
    if (!s.throttle.allowed(nowMs)) {
      s.message = "Too many attempts. Wait, then try again.";
      return;
    }
    auto sealed = vt::vault::load(env.path);
    if (!sealed) {
      s.stored = false;
      s.message = "No saved sign-in";
      return;
    }
    auto c = vt::vault::open(*sealed, s.passphrase, env.binding, &e);
    s.passphrase = vt::Secret();
    if (!c) {
      if (e == Error::Format) {
        s.message = "Saved file is from an older version: forget it and save again";
        return;
      }
      s.throttle.failed(nowMs);
      s.message = e == Error::WrongKeyOrTampered
                      ? "Wrong passphrase, or this vault is from another Vita"
                      : "Vault file is damaged";
      return;
    }
    s.throttle.succeeded();
    s.live = c->server == "live";
    s.account = c->account;
    s.token = c->password;
    s.unlocked = true;
    s.message = "Unlocked. Choose Sign in to connect.";
  }
}
inline void forget(Screen &s, const std::string &path) {
  vt::vault::erase(path);
  s = Screen{};
  s.message = "Saved sign-in erased";
}
} // namespace creds
