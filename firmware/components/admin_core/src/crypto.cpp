// SPDX-License-Identifier: MIT
#include "admin_core/crypto.hpp"

#include <algorithm>
#include <cstring>

namespace beachref::admin::crypto {
namespace {

constexpr uint32_t kK[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

inline uint32_t rotr(uint32_t x, uint32_t n) { return (x >> n) | (x << (32u - n)); }

struct Sha256 {
  uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                   0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  uint8_t buf[64] = {};
  std::size_t buf_len = 0;
  uint64_t total = 0;

  void block(const uint8_t* p) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i)
      w[i] = (static_cast<uint32_t>(p[4 * i]) << 24) | (static_cast<uint32_t>(p[4 * i + 1]) << 16) |
             (static_cast<uint32_t>(p[4 * i + 2]) << 8) | static_cast<uint32_t>(p[4 * i + 3]);
    for (int i = 16; i < 64; ++i) {
      const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
      const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
    for (int i = 0; i < 64; ++i) {
      const uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
      const uint32_t ch = (e & f) ^ (~e & g);
      const uint32_t t1 = k + s1 + ch + kK[i] + w[i];
      const uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
      const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
      const uint32_t t2 = s0 + maj;
      k = g;
      g = f;
      f = e;
      e = d + t1;
      d = c;
      c = b;
      b = a;
      a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    h[4] += e; h[5] += f; h[6] += g; h[7] += k;
  }

  void update(const uint8_t* data, std::size_t len) {
    total += len;
    while (len > 0) {
      const std::size_t n = std::min<std::size_t>(64 - buf_len, len);
      std::memcpy(buf + buf_len, data, n);
      buf_len += n;
      data += n;
      len -= n;
      if (buf_len == 64) {
        block(buf);
        buf_len = 0;
      }
    }
  }

  Digest finish() {
    const uint64_t bits = total * 8;
    const uint8_t pad = 0x80;
    update(&pad, 1);
    const uint8_t zero = 0;
    while (buf_len != 56) update(&zero, 1);
    uint8_t len_be[8];
    for (int i = 0; i < 8; ++i) len_be[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
    update(len_be, 8);
    Digest out{};
    for (int i = 0; i < 8; ++i) {
      out[static_cast<std::size_t>(4 * i)] = static_cast<uint8_t>(h[i] >> 24);
      out[static_cast<std::size_t>(4 * i + 1)] = static_cast<uint8_t>(h[i] >> 16);
      out[static_cast<std::size_t>(4 * i + 2)] = static_cast<uint8_t>(h[i] >> 8);
      out[static_cast<std::size_t>(4 * i + 3)] = static_cast<uint8_t>(h[i]);
    }
    return out;
  }
};

const uint8_t* bytes(const std::string& s) { return reinterpret_cast<const uint8_t*>(s.data()); }

/// HMAC with precomputed inner/outer key pads (reused across PBKDF2 rounds).
struct HmacKey {
  uint8_t ipad[64];
  uint8_t opad[64];
  explicit HmacKey(const std::string& key) {
    uint8_t k[64] = {};
    if (key.size() > 64) {
      const Digest d = sha256(key);
      std::memcpy(k, d.data(), d.size());
    } else {
      std::memcpy(k, key.data(), key.size());
    }
    for (int i = 0; i < 64; ++i) {
      ipad[i] = static_cast<uint8_t>(k[i] ^ 0x36);
      opad[i] = static_cast<uint8_t>(k[i] ^ 0x5c);
    }
  }
  Digest mac(const uint8_t* msg, std::size_t len) const {
    Sha256 inner;
    inner.update(ipad, 64);
    inner.update(msg, len);
    const Digest ih = inner.finish();
    Sha256 outer;
    outer.update(opad, 64);
    outer.update(ih.data(), ih.size());
    return outer.finish();
  }
};

}  // namespace

Digest sha256(const uint8_t* data, std::size_t len) {
  Sha256 s;
  s.update(data, len);
  return s.finish();
}

Digest sha256(const std::string& data) { return sha256(bytes(data), data.size()); }

Digest hmac_sha256(const std::string& key, const std::string& message) {
  return HmacKey(key).mac(bytes(message), message.size());
}

Digest pbkdf2_sha256(const std::string& password, const std::string& salt, uint32_t iterations) {
  const HmacKey key(password);
  std::string first = salt;
  first += std::string("\x00\x00\x00\x01", 4);  // block index 1 (big-endian)
  Digest u = key.mac(bytes(first), first.size());
  Digest t = u;
  for (uint32_t i = 1; i < iterations; ++i) {
    u = key.mac(u.data(), u.size());
    for (std::size_t j = 0; j < t.size(); ++j) t[j] = static_cast<uint8_t>(t[j] ^ u[j]);
  }
  return t;
}

std::string to_hex(const uint8_t* data, std::size_t len) {
  static const char* const kHex = "0123456789abcdef";
  std::string out;
  out.reserve(len * 2);
  for (std::size_t i = 0; i < len; ++i) {
    out += kHex[data[i] >> 4];
    out += kHex[data[i] & 0x0f];
  }
  return out;
}

std::string to_hex(const Digest& d) { return to_hex(d.data(), d.size()); }

bool from_hex(const std::string& hex, std::string* out) {
  if (hex.size() % 2 != 0) return false;
  auto nibble = [](char c, uint8_t* v) {
    if (c >= '0' && c <= '9') *v = static_cast<uint8_t>(c - '0');
    else if (c >= 'a' && c <= 'f') *v = static_cast<uint8_t>(c - 'a' + 10);
    else if (c >= 'A' && c <= 'F') *v = static_cast<uint8_t>(c - 'A' + 10);
    else return false;
    return true;
  };
  std::string r;
  for (std::size_t i = 0; i < hex.size(); i += 2) {
    uint8_t hi = 0, lo = 0;
    if (!nibble(hex[i], &hi) || !nibble(hex[i + 1], &lo)) return false;
    r += static_cast<char>((hi << 4) | lo);
  }
  *out = std::move(r);
  return true;
}

namespace {

std::string base64_with(const char* alphabet, bool pad, const uint8_t* data, std::size_t len) {
  const char* const kAlphabet = alphabet;
  std::string out;
  out.reserve((len + 2) / 3 * 4);
  std::size_t i = 0;
  for (; i + 2 < len; i += 3) {
    const uint32_t n = (static_cast<uint32_t>(data[i]) << 16) | (static_cast<uint32_t>(data[i + 1]) << 8) |
                       data[i + 2];
    out += kAlphabet[(n >> 18) & 63];
    out += kAlphabet[(n >> 12) & 63];
    out += kAlphabet[(n >> 6) & 63];
    out += kAlphabet[n & 63];
  }
  if (len - i == 1) {
    const uint32_t n = static_cast<uint32_t>(data[i]) << 16;
    out += kAlphabet[(n >> 18) & 63];
    out += kAlphabet[(n >> 12) & 63];
  } else if (len - i == 2) {
    const uint32_t n = (static_cast<uint32_t>(data[i]) << 16) | (static_cast<uint32_t>(data[i + 1]) << 8);
    out += kAlphabet[(n >> 18) & 63];
    out += kAlphabet[(n >> 12) & 63];
    out += kAlphabet[(n >> 6) & 63];
  }
  if (pad)
    while (out.size() % 4 != 0) out += '=';
  return out;
}

}  // namespace

std::string base64url(const uint8_t* data, std::size_t len) {
  return base64_with("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_", false, data, len);
}

std::string base64(const uint8_t* data, std::size_t len) {
  return base64_with("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/", true, data, len);
}

bool equal_ct(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return false;
  uint8_t diff = 0;
  for (std::size_t i = 0; i < a.size(); ++i)
    diff = static_cast<uint8_t>(diff | (static_cast<uint8_t>(a[i]) ^ static_cast<uint8_t>(b[i])));
  return diff == 0;
}

}  // namespace beachref::admin::crypto
