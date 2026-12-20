#include "json.hpp"
#include <cstdlib>
namespace vt::json {
namespace {
const Value nothing{};
const std::string empty;
struct Reader {
  std::string_view s;
  std::size_t i = 0;
  int depth = 0, maxDepth;
  void ws() {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r'))
      i++;
  }
  bool lit(std::string_view w) {
    if (s.substr(i, w.size()) != w)
      return false;
    i += w.size();
    return true;
  }
  static void utf8(std::string &out, std::uint32_t c) {
    if (c < 0x80)
      out += char(c);
    else if (c < 0x800)
      out += char(0xc0 | c >> 6), out += char(0x80 | (c & 63));
    else if (c < 0x10000)
      out += char(0xe0 | c >> 12), out += char(0x80 | ((c >> 6) & 63)),
          out += char(0x80 | (c & 63));
    else
      out += char(0xf0 | c >> 18), out += char(0x80 | ((c >> 12) & 63)),
          out += char(0x80 | ((c >> 6) & 63)), out += char(0x80 | (c & 63));
  }
  bool hex4(std::uint32_t &v) {
    if (i + 4 > s.size())
      return false;
    v = 0;
    for (int k = 0; k < 4; k++) {
      char c = s[i++];
      v <<= 4;
      if (c >= '0' && c <= '9')
        v |= c - '0';
      else if (c >= 'a' && c <= 'f')
        v |= c - 'a' + 10;
      else if (c >= 'A' && c <= 'F')
        v |= c - 'A' + 10;
      else
        return false;
    }
    return true;
  }
  bool string(std::string &out) {
    if (i >= s.size() || s[i] != '"')
      return false;
    i++;
    while (i < s.size()) {
      unsigned char c = s[i++];
      if (c == '"')
        return true;
      if (c < 0x20)
        return false;
      if (c != '\\') {
        out += char(c);
        continue;
      }
      if (i >= s.size())
        return false;
      char e = s[i++];
      switch (e) {
      case '"': out += '"'; break;
      case '\\': out += '\\'; break;
      case '/': out += '/'; break;
      case 'b': out += '\b'; break;
      case 'f': out += '\f'; break;
      case 'n': out += '\n'; break;
      case 'r': out += '\r'; break;
      case 't': out += '\t'; break;
      case 'u': {
        std::uint32_t c1;
        if (!hex4(c1))
          return false;
        if (c1 >= 0xd800 && c1 < 0xdc00) {
          std::uint32_t c2;
          if (!lit("\\u") || !hex4(c2) || c2 < 0xdc00 || c2 >= 0xe000)
            return false;
          c1 = 0x10000 + ((c1 - 0xd800) << 10) + (c2 - 0xdc00);
        } else if (c1 >= 0xdc00 && c1 < 0xe000)
          return false;
        utf8(out, c1);
        break;
      }
      default:
        return false;
      }
    }
    return false;
  }
  bool number(Value &v) {
    std::size_t start = i;
    if (i < s.size() && s[i] == '-')
      i++;
    if (i >= s.size())
      return false;
    if (s[i] == '0')
      i++;
    else if (s[i] >= '1' && s[i] <= '9')
      while (i < s.size() && s[i] >= '0' && s[i] <= '9')
        i++;
    else
      return false;
    if (i < s.size() && s[i] == '.') {
      i++;
      std::size_t d = i;
      while (i < s.size() && s[i] >= '0' && s[i] <= '9')
        i++;
      if (i == d)
        return false;
    }
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
      i++;
      if (i < s.size() && (s[i] == '+' || s[i] == '-'))
        i++;
      std::size_t d = i;
      while (i < s.size() && s[i] >= '0' && s[i] <= '9')
        i++;
      if (i == d)
        return false;
    }
    v.type = Value::Number;
    v.text.assign(s.substr(start, i - start));
    return true;
  }
  bool value(Value &v) {
    ws();
    if (i >= s.size())
      return false;
    char c = s[i];
    if (c == '{' || c == '[') {
      if (++depth > maxDepth)
        return false;
      i++;
      bool object = c == '{';
      v.type = object ? Value::Object : Value::Array;
      ws();
      if (i < s.size() && s[i] == (object ? '}' : ']')) {
        i++;
        depth--;
        return true;
      }
      for (;;) {
        if (object) {
          ws();
          std::string key;
          if (!string(key))
            return false;
          ws();
          if (i >= s.size() || s[i++] != ':')
            return false;
          v.members.emplace_back(std::move(key), Value{});
          if (!value(v.members.back().second))
            return false;
        } else {
          v.items.emplace_back();
          if (!value(v.items.back()))
            return false;
        }
        ws();
        if (i >= s.size())
          return false;
        char d = s[i++];
        if (d == ',')
          continue;
        if (d == (object ? '}' : ']')) {
          depth--;
          return true;
        }
        return false;
      }
    }
    if (c == '"') {
      v.type = Value::String;
      return string(v.text);
    }
    if (lit("true")) {
      v.type = Value::Bool;
      v.boolean = true;
      return true;
    }
    if (lit("false")) {
      v.type = Value::Bool;
      return true;
    }
    if (lit("null"))
      return true;
    return number(v);
  }
};
} // namespace

const Value &Value::operator[](std::string_view key) const {
  if (type == Object)
    for (auto &m : members)
      if (m.first == key)
        return m.second;
  return nothing;
}
const Value &Value::operator[](std::size_t k) const {
  return type == Array && k < items.size() ? items[k] : nothing;
}
bool Value::has(std::string_view key) const {
  if (type == Object)
    for (auto &m : members)
      if (m.first == key)
        return true;
  return false;
}
const std::string &Value::str() const {
  return type == String || type == Number ? text : empty;
}
std::optional<std::int64_t> Value::integer() const {
  if (type != String && type != Number)
    return std::nullopt;
  return fixed(text, 0);
}

std::optional<Value> parse(std::string_view text, int maxDepth) {
  Reader r{text, 0, 0, maxDepth};
  Value v;
  if (!r.value(v))
    return std::nullopt;
  r.ws();
  if (r.i != text.size())
    return std::nullopt;
  return v;
}

std::string quote(std::string_view s) {
  std::string out = "\"";
  for (unsigned char c : s) {
    switch (c) {
    case '"': out += "\\\""; break;
    case '\\': out += "\\\\"; break;
    case '\n': out += "\\n"; break;
    case '\r': out += "\\r"; break;
    case '\t': out += "\\t"; break;
    default:
      if (c < 0x20) {
        const char *h = "0123456789abcdef";
        out += "\\u00";
        out += h[c >> 4];
        out += h[c & 15];
      } else
        out += char(c);
    }
  }
  return out + "\"";
}

std::optional<std::int64_t> fixed(std::string_view s, int places) {
  if (s.empty() || places < 0 || places > 12)
    return std::nullopt;
  std::size_t i = 0;
  bool negative = false;
  if (s[0] == '-' || s[0] == '+')
    negative = s[0] == '-', i++;
  constexpr std::int64_t limit = INT64_MAX / 10 - 10;
  std::int64_t whole = 0;
  bool digits = false;
  for (; i < s.size() && s[i] >= '0' && s[i] <= '9'; i++) {
    if (whole > limit)
      return std::nullopt;
    whole = whole * 10 + (s[i] - '0');
    digits = true;
  }
  int used = 0, roundDigit = -1;
  bool sticky = false;
  if (i < s.size() && s[i] == '.') {
    i++;
    for (; i < s.size() && s[i] >= '0' && s[i] <= '9'; i++) {
      digits = true;
      if (used < places) {
        if (whole > limit)
          return std::nullopt;
        whole = whole * 10 + (s[i] - '0');
        used++;
      } else if (roundDigit < 0)
        roundDigit = s[i] - '0';
      else if (s[i] != '0')
        sticky = true;
    }
  }
  if (!digits || i != s.size())
    return std::nullopt;
  (void)sticky; // half away from zero only needs the first dropped digit
  for (; used < places; used++) {
    if (whole > limit)
      return std::nullopt;
    whole *= 10;
  }
  if (roundDigit >= 5)
    whole++;
  return negative ? -whole : whole;
}

std::string decimal(std::int64_t v, int places) {
  bool negative = v < 0;
  std::uint64_t u = negative ? 0 - std::uint64_t(v) : std::uint64_t(v);
  std::string digits = std::to_string(u);
  if (places > 0) {
    if (int(digits.size()) <= places)
      digits.insert(0, places + 1 - digits.size(), '0');
    digits.insert(digits.size() - places, 1, '.');
  }
  return negative ? "-" + digits : digits;
}
} // namespace vt::json
