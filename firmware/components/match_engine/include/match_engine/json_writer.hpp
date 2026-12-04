// SPDX-License-Identifier: MIT
//
// Compact JSON writer shared by the pure components and host tools. UTF-8 passthrough with RFC 8259 escaping of quotes,
// backslashes and control characters. No exceptions, no allocation beyond
// the output string.
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>

namespace beachref::json {

class JsonWriter {
 public:
  JsonWriter& begin_object() { return open('{'); }
  JsonWriter& end_object() { return close('}'); }
  JsonWriter& begin_array() { return open('['); }
  JsonWriter& end_array() { return close(']'); }

  JsonWriter& key(const char* k) {
    comma();
    write_string(k);
    out_ += ':';
    after_key_ = true;
    return *this;
  }

  JsonWriter& value(const std::string& s) {
    comma();
    write_string(s.data(), s.size());
    return *this;
  }
  JsonWriter& value(const char* s) {
    comma();
    write_string(s);
    return *this;
  }
  JsonWriter& value(bool b) { return raw(b ? "true" : "false"); }
  JsonWriter& value(int v) { return raw(std::to_string(v)); }
  JsonWriter& value(unsigned v) { return raw(std::to_string(v)); }
  JsonWriter& value(uint64_t v) { return raw(std::to_string(v)); }
  /// Shortest round-trippable-enough form for settings values ("1.3").
  JsonWriter& value(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.6g", v);
    return raw(buf);
  }
  JsonWriter& null() { return raw("null"); }
  /// Embeds an already-serialized JSON value verbatim (caller guarantees validity).
  JsonWriter& raw_json(const std::string& json) { return raw(json); }

  template <typename T>
  JsonWriter& kv(const char* k, const T& v) {
    key(k);
    return value(v);
  }

  std::string str() && { return std::move(out_); }

 private:
  JsonWriter& open(char c) {
    comma();
    out_ += c;
    first_ = true;
    return *this;
  }
  JsonWriter& close(char c) {
    out_ += c;
    first_ = false;
    return *this;
  }
  JsonWriter& raw(const std::string& s) {
    comma();
    out_ += s;
    return *this;
  }
  void comma() {
    if (after_key_) {
      after_key_ = false;
      first_ = false;
      return;
    }
    if (!first_ && !out_.empty()) out_ += ',';
    first_ = false;
  }
  void write_string(const char* s) { write_string(s, std::strlen(s)); }
  void write_string(const char* s, std::size_t len) {
    out_ += '"';
    for (std::size_t i = 0; i < len; ++i) {
      const auto c = static_cast<unsigned char>(s[i]);
      switch (c) {
        case '"': out_ += "\\\""; break;
        case '\\': out_ += "\\\\"; break;
        case '\n': out_ += "\\n"; break;
        case '\r': out_ += "\\r"; break;
        case '\t': out_ += "\\t"; break;
        default:
          if (c < 0x20) {
            char buf[16];
            std::snprintf(buf, sizeof buf, "\\u%04x", c);
            out_ += buf;
          } else {
            out_ += static_cast<char>(c);
          }
      }
    }
    out_ += '"';
  }

  std::string out_;
  bool first_ = true;
  bool after_key_ = false;
};

}  // namespace beachref::json
