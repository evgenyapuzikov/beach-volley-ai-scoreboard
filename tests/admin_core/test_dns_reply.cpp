// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "admin_core/dns_reply.hpp"

using beachref::admin::captive_dns_reply;

namespace {

const std::array<uint8_t, 4> kIp{192, 168, 4, 1};

std::vector<uint8_t> query(const std::string& name, uint16_t type, uint16_t flags = 0x0100,
                           uint16_t qdcount = 1) {
  std::vector<uint8_t> q{0x12, 0x34, static_cast<uint8_t>(flags >> 8), static_cast<uint8_t>(flags),
                         0, static_cast<uint8_t>(qdcount), 0, 0, 0, 0, 0, 0};
  std::size_t start = 0;
  while (start <= name.size()) {
    std::size_t dot = name.find('.', start);
    if (dot == std::string::npos) dot = name.size();
    q.push_back(static_cast<uint8_t>(dot - start));
    q.insert(q.end(), name.begin() + static_cast<long>(start), name.begin() + static_cast<long>(dot));
    start = dot + 1;
  }
  q.push_back(0);
  q.push_back(static_cast<uint8_t>(type >> 8));
  q.push_back(static_cast<uint8_t>(type));
  q.push_back(0);
  q.push_back(1);  // class IN
  return q;
}

}  // namespace

TEST(CaptiveDns, AnswersARecordWithOwnAddress) {
  const std::vector<uint8_t> q = query("connectivitycheck.gstatic.com", 1);
  std::vector<uint8_t> r;
  ASSERT_TRUE(captive_dns_reply(q.data(), q.size(), kIp, &r));
  ASSERT_EQ(r.size(), q.size() + 16);
  EXPECT_EQ(r[0], 0x12);  // same ID
  EXPECT_EQ(r[1], 0x34);
  EXPECT_EQ(r[2], 0x85);  // QR, AA, RD
  EXPECT_EQ(r[3], 0x80);  // RA, NOERROR
  EXPECT_EQ(r[7], 1);     // one answer
  EXPECT_EQ(r[11], 0);    // no additional records
  EXPECT_TRUE(std::equal(q.begin() + 12, q.end(), r.begin() + 12));  // question echoed
  const std::vector<uint8_t> tail(r.end() - 16, r.end());
  EXPECT_EQ(tail, (std::vector<uint8_t>{0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 192, 168, 4, 1}));
}

TEST(CaptiveDns, OtherTypesGetEmptyAnswer) {
  const std::vector<uint8_t> q = query("captive.apple.com", 28);  // AAAA
  std::vector<uint8_t> r;
  ASSERT_TRUE(captive_dns_reply(q.data(), q.size(), kIp, &r));
  EXPECT_EQ(r.size(), q.size());
  EXPECT_EQ(r[7], 0);
  EXPECT_EQ(r[3] & 0x0f, 0);  // NOERROR
}

TEST(CaptiveDns, RejectsMalformedOrNonQueries) {
  std::vector<uint8_t> r;
  const std::vector<uint8_t> resp = query("a.b", 1, 0x8180);
  EXPECT_FALSE(captive_dns_reply(resp.data(), resp.size(), kIp, &r));
  const std::vector<uint8_t> two = query("a.b", 1, 0x0100, 2);
  EXPECT_FALSE(captive_dns_reply(two.data(), two.size(), kIp, &r));
  const std::vector<uint8_t> notify = query("a.b", 1, 0x2000);  // opcode 4 (NOTIFY)
  EXPECT_FALSE(captive_dns_reply(notify.data(), notify.size(), kIp, &r));
  std::vector<uint8_t> cut = query("example.com", 1);
  cut.resize(cut.size() - 3);
  EXPECT_FALSE(captive_dns_reply(cut.data(), cut.size(), kIp, &r));
  std::vector<uint8_t> label = query("example.com", 1);
  label[12] = 0xC0;  // compression pointer in the question
  EXPECT_FALSE(captive_dns_reply(label.data(), label.size(), kIp, &r));
  EXPECT_FALSE(captive_dns_reply(nullptr, 0, kIp, &r));
  const uint8_t tiny[5] = {0, 0, 0, 0, 0};
  EXPECT_FALSE(captive_dns_reply(tiny, sizeof tiny, kIp, &r));
}

TEST(CaptiveDns, RejectsOverlongName) {
  std::string name;
  for (int i = 0; i < 5; ++i) name += std::string(60, 'a') + ".";
  name += "com";  // > 255 bytes
  const std::vector<uint8_t> q = query(name, 1);
  std::vector<uint8_t> r;
  EXPECT_FALSE(captive_dns_reply(q.data(), q.size(), kIp, &r));
}
