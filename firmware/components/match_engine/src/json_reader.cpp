// SPDX-License-Identifier: MIT
#include "match_engine/json_reader.hpp"

#include <cstring>

namespace beachref::json {

const JsonValue* JsonValue::get(const char* key) const {
  if (type != Type::Object) return nullptr;
  for (std::size_t i = 0; i < keys.size(); ++i)
    if (keys[i] == key) return &items[i];
  return nullptr;
}

bool JsonValue::as_u64(uint64_t* out) const {
  if (type != Type::Number || text.empty()) return false;
  uint64_t v = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') return false;  // rejects '-', '.', 'e'
    const auto d = static_cast<uint64_t>(c - '0');
    if (v > (UINT64_MAX - d) / 10) return false;
    v = v * 10 + d;
  }
  *out = v;
  return true;
}

namespace {

class Parser {
 public:
  Parser(const std::string& s, std::string* error) : s_(s), error_(error) {}

  bool document(JsonValue* out) {
    ws();
    if (!value(out, 0)) return false;
    ws();
    return i_ == s_.size() || fail("trailing characters");
  }

 private:
  bool fail(const char* msg) {
    if (error_) *error_ = std::string(msg) + " at offset " + std::to_string(i_);
    return false;
  }
  bool eof() const { return i_ >= s_.size(); }
  char peek() const { return eof() ? '\0' : s_[i_]; }
  void ws() {
    while (!eof() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) ++i_;
  }
  bool literal(const char* lit) {
    const std::size_t n = std::strlen(lit);
    if (s_.compare(i_, n, lit) != 0) return fail("invalid literal");
    i_ += n;
    return true;
  }

  bool value(JsonValue* v, int depth) {
    if (depth > kJsonMaxDepth) return fail("nesting too deep");
    switch (peek()) {
      case '{': return object(v, depth);
      case '[': return array(v, depth);
      case '"': v->type = JsonValue::Type::String; return string(&v->text);
      case 't': v->type = JsonValue::Type::Bool; v->boolean = true; return literal("true");
      case 'f': v->type = JsonValue::Type::Bool; v->boolean = false; return literal("false");
      case 'n': v->type = JsonValue::Type::Null; return literal("null");
      default: return number(v);
    }
  }

  bool object(JsonValue* v, int depth) {
    v->type = JsonValue::Type::Object;
    ++i_;
    ws();
    if (peek() == '}') return ++i_, true;
    for (;;) {
      ws();
      std::string k;
      if (peek() != '"' || !string(&k)) return fail("expected object key");
      ws();
      if (peek() != ':') return fail("expected ':'");
      ++i_;
      ws();
      v->keys.push_back(std::move(k));
      v->items.emplace_back();
      if (!value(&v->items.back(), depth + 1)) return false;
      ws();
      if (peek() == ',') { ++i_; continue; }
      if (peek() == '}') return ++i_, true;
      return fail("expected ',' or '}'");
    }
  }

  bool array(JsonValue* v, int depth) {
    v->type = JsonValue::Type::Array;
    ++i_;
    ws();
    if (peek() == ']') return ++i_, true;
    for (;;) {
      ws();
      v->items.emplace_back();
      if (!value(&v->items.back(), depth + 1)) return false;
      ws();
      if (peek() == ',') { ++i_; continue; }
      if (peek() == ']') return ++i_, true;
      return fail("expected ',' or ']'");
    }
  }

  bool hex4(uint32_t* out) {
    if (i_ + 4 > s_.size()) return fail("truncated \\u escape");
    uint32_t v = 0;
    for (int k = 0; k < 4; ++k) {
      const char c = s_[i_++];
      uint32_t d;
      if (c >= '0' && c <= '9') d = static_cast<uint32_t>(c - '0');
      else if (c >= 'a' && c <= 'f') d = static_cast<uint32_t>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') d = static_cast<uint32_t>(c - 'A' + 10);
      else return fail("bad hex digit in \\u escape");
      v = (v << 4) | d;
    }
    *out = v;
    return true;
  }

  static void append_utf8(std::string* out, uint32_t cp) {
    if (cp < 0x80) {
      *out += static_cast<char>(cp);
    } else if (cp < 0x800) {
      *out += static_cast<char>(0xC0 | (cp >> 6));
      *out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      *out += static_cast<char>(0xE0 | (cp >> 12));
      *out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      *out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      *out += static_cast<char>(0xF0 | (cp >> 18));
      *out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
      *out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      *out += static_cast<char>(0x80 | (cp & 0x3F));
    }
  }

  bool string(std::string* out) {
    ++i_;  // opening quote
    while (!eof()) {
      const auto c = static_cast<unsigned char>(s_[i_++]);
      if (c == '"') return true;
      if (c < 0x20) return fail("control character in string");
      if (c != '\\') {
        if (c < 0x80) {
          *out += static_cast<char>(c);
          continue;
        }
        auto next_cont = [this](unsigned char* b) {
          if (eof()) return false;
          *b = static_cast<unsigned char>(s_[i_++]);
          return (*b & 0xC0) == 0x80;
        };
        unsigned char b1 = 0, b2 = 0, b3 = 0;
        if (c >= 0xC2 && c <= 0xDF) {
          if (!next_cont(&b1)) return fail("invalid UTF-8 in string");
          *out += static_cast<char>(c);
          *out += static_cast<char>(b1);
        } else if (c >= 0xE0 && c <= 0xEF) {
          if (!next_cont(&b1) || !next_cont(&b2)) return fail("invalid UTF-8 in string");
          if ((c == 0xE0 && b1 < 0xA0) || (c == 0xED && b1 >= 0xA0)) return fail("invalid UTF-8 in string");
          *out += static_cast<char>(c);
          *out += static_cast<char>(b1);
          *out += static_cast<char>(b2);
        } else if (c >= 0xF0 && c <= 0xF4) {
          if (!next_cont(&b1) || !next_cont(&b2) || !next_cont(&b3)) return fail("invalid UTF-8 in string");
          if ((c == 0xF0 && b1 < 0x90) || (c == 0xF4 && b1 > 0x8F)) return fail("invalid UTF-8 in string");
          *out += static_cast<char>(c);
          *out += static_cast<char>(b1);
          *out += static_cast<char>(b2);
          *out += static_cast<char>(b3);
        } else {
          return fail("invalid UTF-8 in string");
        }
        continue;
      }
      if (eof()) break;
      const char e = s_[i_++];
      switch (e) {
        case '"': *out += '"'; break;
        case '\\': *out += '\\'; break;
        case '/': *out += '/'; break;
        case 'b': *out += '\b'; break;
        case 'f': *out += '\f'; break;
        case 'n': *out += '\n'; break;
        case 'r': *out += '\r'; break;
        case 't': *out += '\t'; break;
        case 'u': {
          uint32_t cp = 0;
          if (!hex4(&cp)) return false;
          if (cp >= 0xD800 && cp <= 0xDBFF) {  // high surrogate: need a low one
            uint32_t lo = 0;
            if (s_.compare(i_, 2, "\\u") != 0) return fail("unpaired surrogate");
            i_ += 2;
            if (!hex4(&lo)) return false;
            if (lo < 0xDC00 || lo > 0xDFFF) return fail("unpaired surrogate");
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
          } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            return fail("unpaired surrogate");
          }
          if (cp == 0) return fail("NUL character in string");
          append_utf8(out, cp);
          break;
        }
        default: return fail("invalid escape");
      }
    }
    return fail("unterminated string");
  }

  static bool digit(char c) { return c >= '0' && c <= '9'; }

  bool number(JsonValue* v) {
    const std::size_t start = i_;
    if (peek() == '-') ++i_;
    if (!digit(peek())) return fail("unexpected character");
    if (peek() == '0') ++i_;
    else while (digit(peek())) ++i_;
    if (peek() == '.') {
      ++i_;
      if (!digit(peek())) return fail("bad number");
      while (digit(peek())) ++i_;
    }
    if (peek() == 'e' || peek() == 'E') {
      ++i_;
      if (peek() == '+' || peek() == '-') ++i_;
      if (!digit(peek())) return fail("bad number");
      while (digit(peek())) ++i_;
    }
    v->type = JsonValue::Type::Number;
    v->text = s_.substr(start, i_ - start);
    return true;
  }

  const std::string& s_;
  std::string* error_;
  std::size_t i_ = 0;
};

}  // namespace

bool parse_json(const std::string& in, JsonValue* out, std::string* error) {
  *out = JsonValue{};
  return Parser(in, error).document(out);
}

}  // namespace beachref::json
