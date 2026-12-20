#pragma once
// Small strict JSON reader and string escaper for the OANDA client.
// Rejects trailing data, bad escapes, unpaired surrogates, control characters
// in strings and nesting deeper than a limit. Numbers keep their source text
// so prices can be converted exactly.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
namespace vt::json {
struct Value {
  enum Type { Null, Bool, Number, String, Array, Object } type = Null;
  bool boolean = false;
  std::string text; // string contents, or a number's source text
  std::vector<Value> items;
  std::vector<std::pair<std::string, Value>> members;

  // Missing members and out-of-range items read as null.
  const Value &operator[](std::string_view key) const;
  const Value &operator[](std::size_t i) const;
  bool has(std::string_view key) const;
  bool isNull() const { return type == Null; }
  // A string, or a number's text; empty otherwise.
  const std::string &str() const;
  // Integer from a number or a numeric string (OANDA sends counts as numbers
  // and IDs as strings).
  std::optional<std::int64_t> integer() const;
  std::size_t size() const {
    return type == Array ? items.size() : type == Object ? members.size() : 0;
  }
};
std::optional<Value> parse(std::string_view text, int maxDepth = 32);
// A JSON string literal, quotes included.
std::string quote(std::string_view s);
// Decimal text such as "1.10523" or "-0.5" as an integer scaled by 10^places,
// rounded half away from zero. Rejects exponents, junk and overflow.
std::optional<std::int64_t> fixed(std::string_view s, int places);
// An integer scaled by 10^places back to decimal text ("110523", 5 -> "1.10523").
std::string decimal(std::int64_t v, int places);
} // namespace vt::json
