// SPDX-License-Identifier: MIT
//
// White-box tests for the engine's internal JSON reader (src/json_reader.hpp).
#include <gtest/gtest.h>

#include "json_reader.hpp"

using beachref::detail::JsonValue;
using beachref::detail::parse_json;

namespace {
bool parses(const std::string& s) {
  JsonValue v;
  std::string err;
  return parse_json(s, &v, &err);
}
}  // namespace

TEST(JsonReader, ParsesAllValueTypes) {
  JsonValue v;
  std::string err;
  ASSERT_TRUE(parse_json(R"( {"a":[true,false,null,-1.5e3,"s"],"b":{}} )", &v, &err)) << err;
  ASSERT_TRUE(v.is(JsonValue::Type::Object));
  const JsonValue* a = v.get("a");
  ASSERT_NE(a, nullptr);
  ASSERT_EQ(a->items.size(), 5u);
  EXPECT_TRUE(a->items[0].boolean);
  EXPECT_FALSE(a->items[1].boolean);
  EXPECT_TRUE(a->items[2].is(JsonValue::Type::Null));
  EXPECT_EQ(a->items[3].text, "-1.5e3");
  EXPECT_EQ(a->items[4].text, "s");
  EXPECT_TRUE(v.get("b")->is(JsonValue::Type::Object));
  EXPECT_EQ(v.get("missing"), nullptr);
}

TEST(JsonReader, DecodesEscapesToUtf8) {
  JsonValue v;
  std::string err;
  ASSERT_TRUE(parse_json(R"("q\"b\\s\/n\nt\tué😀")", &v, &err)) << err;
  EXPECT_EQ(v.text, "q\"b\\s/n\nt\tu\xC3\xA9\xF0\x9F\x98\x80");
}

TEST(JsonReader, RejectsMalformedInput) {
  EXPECT_FALSE(parses(""));
  EXPECT_FALSE(parses("{"));
  EXPECT_FALSE(parses(R"({"a":1,})"));
  EXPECT_FALSE(parses(R"({"a" 1})"));
  EXPECT_FALSE(parses(R"({a:1})"));
  EXPECT_FALSE(parses("[1 2]"));
  EXPECT_FALSE(parses("01"));
  EXPECT_FALSE(parses("1."));
  EXPECT_FALSE(parses("tru"));
  EXPECT_FALSE(parses("\"raw\ncontrol\""));
  EXPECT_FALSE(parses(R"("bad \x escape")"));
  EXPECT_FALSE(parses(R"("\ud83d")"));        // lone high surrogate
  EXPECT_FALSE(parses(R"("\ude00")"));        // lone low surrogate
  EXPECT_FALSE(parses(R"("\u12")"));
  EXPECT_FALSE(parses(R"("unterminated)"));
  EXPECT_FALSE(parses("{} extra"));
}

TEST(JsonReader, ErrorReportsOffset) {
  JsonValue v;
  std::string err;
  EXPECT_FALSE(parse_json("[1,]", &v, &err));
  EXPECT_NE(err.find("offset 3"), std::string::npos) << err;
}

TEST(JsonReader, NestingDepthIsBounded) {
  auto nested = [](int n) { return std::string(static_cast<size_t>(n), '[') +
                                   std::string(static_cast<size_t>(n), ']'); };
  EXPECT_TRUE(parses(nested(beachref::detail::kJsonMaxDepth + 1)));
  EXPECT_FALSE(parses(nested(beachref::detail::kJsonMaxDepth + 2)));
  EXPECT_FALSE(parses(nested(100000)));  // must fail cleanly, not overflow the stack
}

TEST(JsonReader, AsU64) {
  JsonValue v;
  std::string err;
  uint64_t n = 0;
  ASSERT_TRUE(parse_json("[0,18446744073709551615,18446744073709551616,-1,1.0,1e3,\"7\"]", &v, &err));
  EXPECT_TRUE(v.items[0].as_u64(&n));
  EXPECT_EQ(n, 0u);
  EXPECT_TRUE(v.items[1].as_u64(&n));
  EXPECT_EQ(n, UINT64_MAX);
  EXPECT_FALSE(v.items[2].as_u64(&n));  // overflow
  EXPECT_FALSE(v.items[3].as_u64(&n));
  EXPECT_FALSE(v.items[4].as_u64(&n));
  EXPECT_FALSE(v.items[5].as_u64(&n));
  EXPECT_FALSE(v.items[6].as_u64(&n));  // string, not number
}
