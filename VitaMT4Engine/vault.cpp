#include "vault.hpp"
#include <cstdio>
#include <memory>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#ifndef HOST_TEST
#include <psp2/kernel/openpsid.h>
#include <psp2/kernel/rng.h>
#endif
namespace vt {
Secret &Secret::operator=(const Secret &o) {
  if (this != &o) {
    OPENSSL_cleanse(&s[0], s.size());
    s = o.s;
  }
  return *this;
}
Secret::~Secret() { OPENSSL_cleanse(&s[0], s.size()); }
namespace vault {
namespace {
constexpr std::size_t saltLen = 16, nonceLen = 12, tagLen = 16, keyLen = 32,
                      headerLen = 4 + 4 + saltLen + nonceLen + 4;
constexpr std::uint32_t minIterations = 10000, maxIterations = 10000000;
constexpr std::uint32_t maxPayload = 4096;
void put32(Bytes &b, std::uint32_t v) {
  for (int i = 0; i < 4; i++)
    b.push_back(std::uint8_t(v >> (8 * i)));
}
std::uint32_t get32(const std::uint8_t *p) {
  return p[0] | p[1] << 8 | p[2] << 16 | std::uint32_t(p[3]) << 24;
}
// Wipes itself; holds key material and plaintext.
struct Wiped : Bytes {
  using Bytes::Bytes;
  ~Wiped() { OPENSSL_cleanse(data(), size()); }
};
using Ctx = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
bool derive(const Secret &pass, const std::uint8_t *salt, std::uint32_t iter,
            Wiped &key) {
  key.assign(keyLen, 0);
  return PKCS5_PBKDF2_HMAC(pass.reveal().data(), int(pass.reveal().size()),
                           salt, saltLen, int(iter), EVP_sha256(), keyLen,
                           key.data()) == 1;
}
// Additional authenticated data: the header plus the device binding.
Bytes aad(const std::uint8_t *header, const Bytes &binding) {
  Bytes a(header, header + headerLen);
  a.insert(a.end(), binding.begin(), binding.end());
  return a;
}
void fail(Error *e, Error v) {
  if (e)
    *e = v;
}
} // namespace

std::optional<Bytes> seal(const Credential &c, const Secret &pass,
                          const Bytes &binding, Random random,
                          std::uint32_t iter, Error *error) {
  fail(error, Error::None);
  if (pass.reveal().size() < minPassphrase || c.server.empty() || c.account.empty() ||
      c.password.empty())
    return fail(error, Error::Weak), std::nullopt;
  if (binding.empty())
    return fail(error, Error::Crypto), std::nullopt;
  if (iter < minIterations || iter > maxIterations)
    return fail(error, Error::Format), std::nullopt;
  // Plaintext: u32 server length | server | u32 account length | account |
  // password
  Wiped plain;
  put32(plain, std::uint32_t(c.server.size()));
  plain.insert(plain.end(), c.server.begin(), c.server.end());
  put32(plain, std::uint32_t(c.account.size()));
  plain.insert(plain.end(), c.account.begin(), c.account.end());
  auto &pw = c.password.reveal();
  plain.insert(plain.end(), pw.begin(), pw.end());
  if (plain.size() > maxPayload)
    return fail(error, Error::Format), std::nullopt;

  Bytes out{'V', 'T', 'V', '2'};
  put32(out, iter);
  out.resize(8 + saltLen + nonceLen);
  if (!random(out.data() + 8, saltLen + nonceLen))
    return fail(error, Error::Crypto), std::nullopt;
  put32(out, std::uint32_t(plain.size()));
  const std::uint8_t *salt = out.data() + 8, *nonce;
  Bytes extra = aad(out.data(), binding);
  Wiped key;
  if (!derive(pass, salt, iter, key))
    return fail(error, Error::Crypto), std::nullopt;
  Ctx ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
  int n = 0;
  out.resize(headerLen + plain.size() + tagLen);
  std::uint8_t *ct = out.data() + headerLen;
  // out.data() may move on resize, so recompute pointers after it.
  salt = out.data() + 8, nonce = salt + saltLen;
  if (!ctx ||
      EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, nullptr,
                         nullptr) != 1 ||
      EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_IVLEN, nonceLen,
                          nullptr) != 1 ||
      EVP_EncryptInit_ex(ctx.get(), nullptr, nullptr, key.data(), nonce) != 1 ||
      EVP_EncryptUpdate(ctx.get(), nullptr, &n, extra.data(),
                        int(extra.size())) != 1 ||
      EVP_EncryptUpdate(ctx.get(), ct, &n, plain.data(), int(plain.size())) !=
          1 ||
      EVP_EncryptFinal_ex(ctx.get(), ct + n, &n) != 1 ||
      EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, tagLen,
                          ct + plain.size()) != 1)
    return fail(error, Error::Crypto), std::nullopt;
  return out;
}

std::optional<Credential> open(const Bytes &in, const Secret &pass,
                               const Bytes &binding, Error *error) {
  fail(error, Error::None);
  if (binding.empty())
    return fail(error, Error::Crypto), std::nullopt;
  if (in.size() < headerLen + tagLen || in[0] != 'V' || in[1] != 'T' ||
      in[2] != 'V' || in[3] != '2')
    return fail(error, Error::Format), std::nullopt;
  std::uint32_t iter = get32(&in[4]), len = get32(&in[headerLen - 4]);
  if (iter < minIterations || iter > maxIterations || len > maxPayload ||
      in.size() != headerLen + len + tagLen)
    return fail(error, Error::Format), std::nullopt;
  const std::uint8_t *salt = &in[8], *nonce = salt + saltLen,
                     *ct = &in[headerLen], *tag = ct + len;
  Wiped key, plain(len + 1);
  if (!derive(pass, salt, iter, key))
    return fail(error, Error::Crypto), std::nullopt;
  Bytes extra = aad(in.data(), binding);
  Ctx ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
  int n = 0;
  if (!ctx ||
      EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, nullptr,
                         nullptr) != 1 ||
      EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_IVLEN, nonceLen,
                          nullptr) != 1 ||
      EVP_DecryptInit_ex(ctx.get(), nullptr, nullptr, key.data(), nonce) != 1 ||
      EVP_DecryptUpdate(ctx.get(), nullptr, &n, extra.data(),
                        int(extra.size())) != 1 ||
      EVP_DecryptUpdate(ctx.get(), plain.data(), &n, ct, int(len)) != 1 ||
      EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG, tagLen,
                          const_cast<std::uint8_t *>(tag)) != 1)
    return fail(error, Error::Crypto), std::nullopt;
  if (EVP_DecryptFinal_ex(ctx.get(), plain.data() + n, &n) != 1)
    return fail(error, Error::WrongKeyOrTampered), std::nullopt;
  // Authenticated, so the structure was written by seal(); still bound-check.
  if (len < 4 + 4)
    return fail(error, Error::Format), std::nullopt;
  std::uint32_t slen = get32(plain.data());
  if (slen == 0 || slen > len - 8)
    return fail(error, Error::Format), std::nullopt;
  std::uint32_t alen = get32(plain.data() + 4 + slen);
  if (alen == 0 || alen > len - 8 - slen)
    return fail(error, Error::Format), std::nullopt;
  Credential c;
  c.server.assign(reinterpret_cast<char *>(&plain[4]), slen);
  c.account.assign(reinterpret_cast<char *>(&plain[8 + slen]), alen);
  std::size_t used = 8 + slen + alen;
  std::string pw(reinterpret_cast<char *>(&plain[used]), len - used);
  c.password = Secret(pw);
  OPENSSL_cleanse(&pw[0], pw.size());
  return c;
}

bool save(const std::string &path, const Bytes &sealed) {
  std::string tmp = path + ".tmp";
  FILE *f = std::fopen(tmp.c_str(), "wb");
  if (!f)
    return false;
  bool ok = std::fwrite(sealed.data(), 1, sealed.size(), f) == sealed.size();
  ok = std::fflush(f) == 0 && ok;
  ok = std::fclose(f) == 0 && ok;
  if (ok) {
    std::remove(path.c_str()); // Vita rename does not replace existing files
    ok = std::rename(tmp.c_str(), path.c_str()) == 0;
  }
  if (!ok)
    std::remove(tmp.c_str());
  return ok;
}
std::optional<Bytes> load(const std::string &path) {
  FILE *f = std::fopen(path.c_str(), "rb");
  if (!f)
    return std::nullopt;
  Bytes b;
  std::uint8_t buf[512];
  std::size_t n;
  while ((n = std::fread(buf, 1, sizeof buf, f)) > 0 &&
         b.size() <= headerLen + maxPayload + tagLen)
    b.insert(b.end(), buf, buf + n);
  bool err = std::ferror(f);
  std::fclose(f);
  if (err)
    return std::nullopt;
  return b;
}
bool erase(const std::string &path) {
  if (auto b = load(path)) {
    Bytes zero(b->size(), 0);
    if (FILE *f = std::fopen(path.c_str(), "r+b")) {
      std::fwrite(zero.data(), 1, zero.size(), f);
      std::fclose(f);
    }
  }
  std::remove((path + ".tmp").c_str());
  return std::remove(path.c_str()) == 0;
}
void Throttle::failed(std::uint64_t now) {
  constexpr std::uint64_t maxWait = 5 * 60 * 1000;
  if (++failures < 3)
    return;
  std::uint64_t wait = 1000;
  for (unsigned i = 3; i < failures && wait < maxWait; i++)
    wait *= 2;
  notBefore = now + (wait < maxWait ? wait : maxWait);
}
} // namespace vault
#ifndef HOST_TEST
bool vitaRandom(std::uint8_t *out, std::size_t n) {
  while (n) {
    std::size_t chunk = n < 64 ? n : 64;
    if (sceKernelGetRandomNumber(out, chunk) < 0)
      return false;
    out += chunk, n -= chunk;
  }
  return true;
}
vault::Bytes vitaBinding() {
  SceKernelOpenPsId id{};
  if (sceKernelGetOpenPsId(&id) < 0)
    return {};
  return vault::Bytes(id.id, id.id + sizeof id.id);
}
#endif
} // namespace vt
