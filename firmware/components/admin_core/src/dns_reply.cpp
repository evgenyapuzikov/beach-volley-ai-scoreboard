// SPDX-License-Identifier: MIT
#include "admin_core/dns_reply.hpp"

namespace beachref::admin {

namespace {
constexpr std::size_t kHeader = 12;
constexpr uint16_t kTypeA = 1;
constexpr uint16_t kTypeAny = 255;
constexpr uint16_t kClassIn = 1;

uint16_t be16(const uint8_t* p) { return static_cast<uint16_t>((p[0] << 8) | p[1]); }
void put16(std::vector<uint8_t>* v, uint16_t x) {
  v->push_back(static_cast<uint8_t>(x >> 8));
  v->push_back(static_cast<uint8_t>(x & 0xff));
}
}  // namespace

bool captive_dns_reply(const uint8_t* q, std::size_t len, const std::array<uint8_t, 4>& ipv4,
                       std::vector<uint8_t>* reply) {
  if (!q || len < kHeader) return false;
  const uint16_t flags = be16(q + 2);
  if (flags & 0x8000) return false;           // a response, not a query
  if ((flags >> 11) & 0x0f) return false;     // opcode other than QUERY
  if (be16(q + 4) != 1) return false;         // exactly one question
  // QNAME: labels up to 63 bytes, name up to 255; no compression in questions.
  std::size_t pos = kHeader;
  std::size_t name_len = 0;
  for (;;) {
    if (pos >= len) return false;
    const uint8_t l = q[pos];
    if (l == 0) {
      ++pos;
      break;
    }
    if (l > 63) return false;
    name_len += l + 1u;
    if (name_len > 255) return false;
    pos += 1u + l;
  }
  if (pos + 4 > len) return false;
  const uint16_t qtype = be16(q + pos);
  const uint16_t qclass = be16(q + pos + 2);
  const std::size_t question_end = pos + 4;
  const bool answer = qclass == kClassIn && (qtype == kTypeA || qtype == kTypeAny);

  reply->clear();
  reply->reserve(question_end + 16);
  reply->push_back(q[0]);  // ID
  reply->push_back(q[1]);
  // QR=1, AA=1, RD copied from the query, RA=1, RCODE=0.
  put16(reply, static_cast<uint16_t>(0x8400 | (flags & 0x0100) | 0x0080));
  put16(reply, 1);                           // QDCOUNT
  put16(reply, static_cast<uint16_t>(answer ? 1 : 0));  // ANCOUNT
  put16(reply, 0);                           // NSCOUNT
  put16(reply, 0);                           // ARCOUNT (EDNS dropped)
  reply->insert(reply->end(), q + kHeader, q + question_end);
  if (answer) {
    put16(reply, 0xC00C);                    // name: pointer to the question
    put16(reply, kTypeA);
    put16(reply, kClassIn);
    put16(reply, 0);                         // TTL 60 s
    put16(reply, 60);
    put16(reply, 4);                         // RDLENGTH
    reply->insert(reply->end(), ipv4.begin(), ipv4.end());
  }
  return true;
}

}  // namespace beachref::admin
