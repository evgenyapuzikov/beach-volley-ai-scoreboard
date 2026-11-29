// SPDX-License-Identifier: MIT
//
// Minimal strict JSON reader shared by the pure components (player registry,
// voice tool dispatch) and host tools. RFC 8259 grammar,
// \uXXXX escapes (incl. surrogate pairs) decoded to UTF-8, bounded nesting
// depth so hostile input cannot exhaust a small embedded task stack.
// No exceptions.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace beachref::json {

class JsonValue {
 public:
  enum class Type : uint8_t { Null, Bool, Number, String, Array, Object };

  Type type = Type::Null;
  bool boolean = false;
  std::string text;               // String: decoded UTF-8; Number: raw literal
  std::vector<JsonValue> items;   // Array elements, or Object values
  std::vector<std::string> keys;  // Object keys (parallel to items)

  bool is(Type t) const { return type == t; }
  /// Object member lookup (first match); nullptr if absent or not an object.
  const JsonValue* get(const char* key) const;
  /// Non-negative integer literal without fraction/exponent that fits uint64.
  bool as_u64(uint64_t* out) const;
};

inline constexpr int kJsonMaxDepth = 16;

/// Parses `in` into `out`. Returns false (with a message) on malformed input.
bool parse_json(const std::string& in, JsonValue* out, std::string* error);

}  // namespace beachref::json
