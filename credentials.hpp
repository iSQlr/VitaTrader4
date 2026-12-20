#pragma once
// Broker sign-in form backed by the encrypted vault (VitaMT4Engine/vault).
//
// cTrader (for example an IC Markets cTrader account) needs the user's own
// Open API application (client ID and secret) and an access token; OANDA needs
// only an API token. Secrets are kept in memory only while needed; the vault
// stores the broker, environment, account and secrets sealed with the
// user's passphrase.
#include "VitaMT4Engine/vault.hpp"
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <string>
namespace creds {
enum Field {
  Provider,
  Environment,
  Account,
  ClientId,
  ClientSecret,
  Token,
  Import,
  Passphrase,
  SignIn,
  Save,
  Unlock,
  Forget,
  Count
};
inline const char *fieldNames[] = {"Broker",        "Environment",  "Account number", "Client ID",
                                   "Client secret", "Access token", "Import sign-in file", "Passphrase",
                                   "Sign in",       "Save to vault", "Unlock vault",  "Forget saved sign-in"};
struct Screen {
  bool ctrader = true;  // cTrader Open API, else OANDA v20
  bool live = false;    // live account instead of demo
  std::string account;  // empty: the token's first account
  std::string clientId; // cTrader application
  vt::Secret clientSecret, token, passphrase;
  int field = 0;
  bool stored = false, unlocked = false, confirmForget = false;
  std::string message;
  vt::vault::Throttle throttle;
  enum Work { Idle, Saving, Unlocking, Importing } work = Idle;
};
// A cTrader account number (digits) or an OANDA account ID (digits and dashes).
inline bool validAccount(const std::string &s) {
  if (s.empty() || s.size() > 32)
    return false;
  for (char c : s)
    if (!((c >= '0' && c <= '9') || c == '-'))
      return false;
  return true;
}
// Tokens, IDs and secrets: printable ASCII without spaces or quotes.
inline bool printable(const std::string &s, std::size_t min, std::size_t max) {
  if (s.size() < min || s.size() > max)
    return false;
  for (unsigned char c : s)
    if (c < 33 || c > 126 || c == '"' || c == '\\')
      return false;
  return true;
}
inline bool validToken(const std::string &s) { return printable(s, 16, 512); }
inline const char *signInProblem(const Screen &s) {
  if (s.ctrader && !printable(s.clientId, 4, 128))
    return "Enter or import your cTrader app's client ID";
  if (s.ctrader && !printable(s.clientSecret.reveal(), 8, 256))
    return "Enter or import your cTrader app's client secret";
  if (!validToken(s.token.reveal()))
    return "Enter or import the access token first";
  if (!s.account.empty() && !validAccount(s.account))
    return "Account number is digits only";
  return nullptr;
}
// Returns an error message, or nullptr when the form can be saved.
inline const char *saveProblem(const Screen &s) {
  if (auto p = signInProblem(s))
    return p;
  if (s.account.empty())
    return "Sign in once (or enter the account number) before saving";
  if (s.passphrase.reveal().size() < vt::vault::minPassphrase || s.passphrase.reveal().size() > 128)
    return "Passphrase must be at least 6 characters";
  return nullptr;
}
inline std::string trimmed(std::string t) {
  while (!t.empty() && (t.back() == ' ' || t.back() == '\n' || t.back() == '\r' || t.back() == '\t'))
    t.pop_back();
  std::size_t start = t.find_first_not_of(" \t");
  t.erase(0, start == std::string::npos ? t.size() : start);
  return t;
}
// Accepts text from the keyboard for a field. Returns false if rejected.
inline bool enter(Screen &s, int field, const std::string &input) {
  s.message.clear();
  s.confirmForget = false;
  std::string text = trimmed(input);
  bool ok = false;
  switch (field) {
  case Account:
    ok = text.empty() || validAccount(text);
    if (ok)
      s.account = text;
    else
      s.message = "Account number is digits only";
    break;
  case ClientId:
    ok = printable(text, 4, 128);
    if (ok)
      s.clientId = text;
    else
      s.message = "That doesn't look like a client ID";
    break;
  case ClientSecret:
    ok = printable(text, 8, 256);
    if (ok)
      s.clientSecret = vt::Secret(text);
    else
      s.message = "That doesn't look like a client secret";
    break;
  case Token:
    ok = validToken(text);
    if (ok)
      s.token = vt::Secret(text);
    else
      s.message = "That doesn't look like an access token";
    break;
  case Passphrase:
    s.passphrase = vt::Secret(input);
    ok = true;
    break;
  }
  std::fill(text.begin(), text.end(), '\0');
  return ok;
}
struct Env {
  std::string path;      // sealed vault
  std::string tokenPath; // plaintext sign-in file dropped over FTP, deleted on import
  vt::vault::Bytes binding;
  vt::vault::Random random;
  std::uint32_t iterations = vt::vault::defaultIterations;
};
// Reads at most 4 KiB.
inline bool readFile(const std::string &path, std::string &out) {
  FILE *f = std::fopen(path.c_str(), "rb");
  if (!f)
    return false;
  char buf[4097];
  std::size_t n = std::fread(buf, 1, 4096, f);
  std::fclose(f);
  out.assign(buf, n);
  std::fill(buf, buf + sizeof buf, '\0');
  if (out.compare(0, 3, "\xef\xbb\xbf") == 0)
    out.erase(0, 3);
  return true;
}
// The sign-in file: key=value lines (client_id, client_secret, access_token,
// account, broker=ctrader|oanda, environment=demo|live), or a bare token on
// the first line. Returns how many values were taken.
inline int importText(Screen &s, const std::string &text) {
  int taken = 0;
  std::size_t at = 0;
  bool keyed = text.find('=') != std::string::npos;
  while (at <= text.size()) {
    std::size_t end = text.find('\n', at);
    std::string line = trimmed(text.substr(at, end == std::string::npos ? std::string::npos : end - at));
    at = end == std::string::npos ? text.size() + 1 : end + 1;
    if (line.empty() || line[0] == '#')
      continue;
    if (!keyed) { // a bare token
      if (enter(s, Token, line))
        taken++;
      std::fill(line.begin(), line.end(), '\0');
      break;
    }
    auto eq = line.find('=');
    if (eq == std::string::npos)
      continue;
    std::string key = trimmed(line.substr(0, eq)), value = trimmed(line.substr(eq + 1));
    for (auto &c : key)
      c = char(std::tolower((unsigned char)c));
    int f = key == "client_id" || key == "clientid"                 ? ClientId
            : key == "client_secret" || key == "clientsecret"       ? ClientSecret
            : key == "access_token" || key == "token" || key == "accesstoken" ? Token
            : key == "account" || key == "login"                    ? Account
                                                                    : -1;
    if (f >= 0 && enter(s, f, value))
      taken++;
    else if (key == "broker")
      s.ctrader = value != "oanda", taken++;
    else if (key == "environment")
      s.live = value == "live", taken++;
    std::fill(line.begin(), line.end(), '\0');
    std::fill(value.begin(), value.end(), '\0');
  }
  s.message.clear();
  return taken;
}
// Runs queued work. Called a frame after it is queued so "Working" shows.
inline void perform(Screen &s, const Env &env, std::uint64_t nowMs) {
  using vt::vault::Error;
  auto work = s.work;
  s.work = Screen::Idle;
  Error e = Error::None;
  if (work == Screen::Importing) {
    std::string t;
    if (!readFile(env.tokenPath, t)) {
      s.message = "No sign-in file. Copy it to ux0:data/VTRD00001/token.txt";
      return;
    }
    int taken = importText(s, t);
    std::fill(t.begin(), t.end(), '\0');
    vt::vault::erase(env.tokenPath); // the plaintext copy goes either way
    s.message = taken ? "Imported " + std::to_string(taken) + " values; the file was deleted."
                      : "token.txt held nothing usable; the file was deleted.";
  } else if (work == Screen::Saving) {
    if (auto problem = saveProblem(s)) {
      s.message = problem;
      return;
    }
    vt::Credential c;
    c.server = std::string(s.ctrader ? "ct-" : "") + (s.live ? "live" : s.ctrader ? "demo" : "practice");
    c.account = s.account;
    std::string packed = s.token.reveal();
    if (s.ctrader)
      packed += "\n" + s.clientId + "\n" + s.clientSecret.reveal();
    c.password = vt::Secret(packed);
    std::fill(packed.begin(), packed.end(), '\0');
    auto sealed = vt::vault::seal(c, s.passphrase, env.binding, env.random, env.iterations, &e);
    if (!sealed || !vt::vault::save(env.path, *sealed)) {
      s.message = e == Error::Crypto ? "Could not encrypt: device key unavailable" : "Could not write the vault file";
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
      s.message = e == Error::WrongKeyOrTampered ? "Wrong passphrase, or this vault is from another Vita"
                                                 : "Vault file is damaged";
      return;
    }
    s.throttle.succeeded();
    s.ctrader = c->server.compare(0, 3, "ct-") == 0;
    s.live = c->server == "live" || c->server == "ct-live";
    s.account = c->account;
    const std::string &all = c->password.reveal();
    auto a = all.find('\n');
    s.token = vt::Secret(all.substr(0, a));
    if (s.ctrader && a != std::string::npos) {
      auto b = all.find('\n', a + 1);
      s.clientId = all.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
      s.clientSecret = vt::Secret(b == std::string::npos ? "" : all.substr(b + 1));
    }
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
