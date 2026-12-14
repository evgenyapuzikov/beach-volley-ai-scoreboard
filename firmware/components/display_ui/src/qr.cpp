// SPDX-License-Identifier: MIT
// QR code versions 1-2, level L, alphanumeric (ISO/IEC 18004). Structure after
// Project Nayuki's QR Code generator (MIT), cut down to what the panel needs.
#include "display_ui/qr.hpp"

#include <array>
#include <cstdint>
#include <algorithm>
#include <cstdlib>

namespace beachref::display {

namespace {

constexpr const char* kAlnum = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:";

struct VersionInfo {
  int size, data_codewords, ec_codewords, alnum_capacity, align;  // align: 0 none, else centre
};
constexpr VersionInfo kVersions[2] = {{21, 19, 7, 25, 0}, {25, 34, 10, 47, 18}};
// Fixed buffers for the biggest version: no heap while encoding.
constexpr int kMaxSize = 25;
constexpr std::size_t kMaxCodewords = 44;  // 34 data + 10 EC
constexpr std::size_t kMaxEc = 10;

int alnum_value(char c) {
  for (int i = 0; kAlnum[i]; ++i)
    if (kAlnum[i] == c) return i;
  return -1;
}

// ---- Reed-Solomon over GF(256), polynomial 0x11D ------------------------------------

uint8_t gf_mul(uint8_t x, uint8_t y) {
  int z = 0;
  for (int i = 7; i >= 0; --i) {
    z = (z << 1) ^ ((z >> 7) * 0x11D);
    z ^= ((y >> i) & 1) * x;
  }
  return static_cast<uint8_t>(z);
}

using Bytes = std::array<uint8_t, kMaxEc>;  // the first `degree` entries are used

Bytes rs_divisor(std::size_t degree) {
  Bytes result{};
  result[degree - 1] = 1;
  uint8_t root = 1;
  for (std::size_t i = 0; i < degree; ++i) {
    for (std::size_t j = 0; j < degree; ++j) {
      result[j] = gf_mul(result[j], root);
      if (j + 1 < degree) result[j] = static_cast<uint8_t>(result[j] ^ result[j + 1]);
    }
    root = gf_mul(root, 0x02);
  }
  return result;
}

Bytes rs_remainder(const uint8_t* data, std::size_t len, const Bytes& divisor, std::size_t degree) {
  Bytes result{};
  for (std::size_t k = 0; k < len; ++k) {
    const uint8_t factor = static_cast<uint8_t>(data[k] ^ result[0]);
    for (std::size_t i = 0; i + 1 < degree; ++i) result[i] = result[i + 1];  // shift left
    result[degree - 1] = 0;
    for (std::size_t i = 0; i < degree; ++i)
      result[i] = static_cast<uint8_t>(result[i] ^ gf_mul(divisor[i], factor));
  }
  return result;
}

// ---- Matrix --------------------------------------------------------------------------

struct Matrix {
  int size;
  std::array<bool, kMaxSize * kMaxSize> dark{}, function{};  // the first size * size are used
  explicit Matrix(int n) : size(n) {}
  std::size_t idx(int x, int y) const { return static_cast<std::size_t>(y * size + x); }
  void set_function(int x, int y, bool d) {
    dark[idx(x, y)] = d;
    function[idx(x, y)] = true;
  }
};

void draw_finder(Matrix* m, int cx, int cy) {
  for (int dy = -4; dy <= 4; ++dy)
    for (int dx = -4; dx <= 4; ++dx) {
      const int x = cx + dx, y = cy + dy;
      if (x < 0 || y < 0 || x >= m->size || y >= m->size) continue;
      const int dist = std::abs(dx) > std::abs(dy) ? std::abs(dx) : std::abs(dy);
      m->set_function(x, y, dist != 2 && dist != 4);
    }
}

void draw_alignment(Matrix* m, int cx, int cy) {
  for (int dy = -2; dy <= 2; ++dy)
    for (int dx = -2; dx <= 2; ++dx) {
      const int dist = std::abs(dx) > std::abs(dy) ? std::abs(dx) : std::abs(dy);
      m->set_function(cx + dx, cy + dy, dist != 1);
    }
}

void draw_format(Matrix* m, int mask) {
  const int data = (1 << 3) | mask;  // level L = 01
  int rem = data;
  for (int i = 0; i < 10; ++i) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
  const int bits = ((data << 10) | rem) ^ 0x5412;
  auto bit = [bits](int i) { return ((bits >> i) & 1) != 0; };
  const int n = m->size;
  for (int i = 0; i <= 5; ++i) m->set_function(8, i, bit(i));
  m->set_function(8, 7, bit(6));
  m->set_function(8, 8, bit(7));
  m->set_function(7, 8, bit(8));
  for (int i = 9; i < 15; ++i) m->set_function(14 - i, 8, bit(i));
  for (int i = 0; i < 8; ++i) m->set_function(n - 1 - i, 8, bit(i));
  for (int i = 8; i < 15; ++i) m->set_function(8, n - 15 + i, bit(i));
  m->set_function(8, n - 8, true);  // the dark module
}

void draw_function_patterns(Matrix* m, const VersionInfo& v) {
  const int n = m->size;
  for (int i = 0; i < n; ++i) {  // timing
    m->set_function(6, i, i % 2 == 0);
    m->set_function(i, 6, i % 2 == 0);
  }
  draw_finder(m, 3, 3);
  draw_finder(m, n - 4, 3);
  draw_finder(m, 3, n - 4);
  if (v.align) draw_alignment(m, v.align, v.align);
  draw_format(m, 0);  // reserves the format areas; redrawn with the real mask
}

void draw_codewords(Matrix* m, const uint8_t* data, std::size_t len) {
  const int n = m->size;
  std::size_t i = 0;
  for (int right = n - 1; right >= 1; right -= 2) {
    if (right == 6) right = 5;
    for (int vert = 0; vert < n; ++vert) {
      for (int j = 0; j < 2; ++j) {
        const int x = right - j;
        const bool upward = ((right + 1) & 2) == 0;
        const int y = upward ? n - 1 - vert : vert;
        if (!m->function[m->idx(x, y)] && i < len * 8) {
          m->dark[m->idx(x, y)] = ((data[i >> 3] >> (7 - (i & 7))) & 1) != 0;
          ++i;
        }
      }
    }
  }
}

bool mask_bit(int mask, int x, int y) {
  switch (mask) {
    case 0: return (x + y) % 2 == 0;
    case 1: return y % 2 == 0;
    case 2: return x % 3 == 0;
    case 3: return (x + y) % 3 == 0;
    case 4: return (x / 3 + y / 2) % 2 == 0;
    case 5: return x * y % 2 + x * y % 3 == 0;
    case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
    default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
  }
}

void apply_mask(Matrix* m, int mask) {
  for (int y = 0; y < m->size; ++y)
    for (int x = 0; x < m->size; ++x)
      if (!m->function[m->idx(x, y)] && mask_bit(mask, x, y)) m->dark[m->idx(x, y)] = !m->dark[m->idx(x, y)];
}

/// Penalty rules N1-N4 (lower is better).
long penalty(const Matrix& m) {
  const int n = m.size;
  long score = 0;
  auto dark = [&m](int x, int y) { return m.dark[m.idx(x, y)]; };
  // N1: runs of 5+ same-colour modules in a row / column.
  for (int pass = 0; pass < 2; ++pass)
    for (int a = 0; a < n; ++a) {
      int run = 1;
      for (int b = 1; b <= n; ++b) {
        const bool same = b < n && (pass == 0 ? dark(b, a) == dark(b - 1, a) : dark(a, b) == dark(a, b - 1));
        if (same) {
          ++run;
        } else {
          if (run >= 5) score += 3 + (run - 5);
          run = 1;
        }
      }
    }
  // N2: 2x2 blocks of one colour.
  for (int y = 0; y + 1 < n; ++y)
    for (int x = 0; x + 1 < n; ++x) {
      const bool c = dark(x, y);
      if (c == dark(x + 1, y) && c == dark(x, y + 1) && c == dark(x + 1, y + 1)) score += 3;
    }
  // N3: dark-light-dark-dark-dark-light-dark with 4 light modules (or the
  // symbol edge) before or after it; each found once (ISO/IEC 18004:2015 7.8.3).
  static constexpr std::array<bool, 7> kPattern{true, false, true, true, true, false, true};
  std::array<bool, kMaxSize> seq{};
  auto light_span = [&seq, n](int from, int to) {  // [from, to) clamped: all light?
    for (int k = from < 0 ? 0 : from; k < (to > n ? n : to); ++k)
      if (seq[static_cast<std::size_t>(k)]) return false;
    return true;
  };
  auto n3 = [&](void) {
    long found = 0;
    int idx = 0;
    while (idx + 7 <= n) {
      bool match = true;
      for (int k = 0; k < 7 && match; ++k) match = seq[static_cast<std::size_t>(idx + k)] == kPattern[static_cast<std::size_t>(k)];
      if (!match) {
        ++idx;
        continue;
      }
      if (idx == 0 || idx == n - 7 || light_span(idx - 4, idx) || light_span(idx + 7, idx + 11)) {
        found += 40;
        idx += 7;
      } else {
        idx += 4;
      }
    }
    return found;
  };
  for (int a = 0; a < n; ++a) {
    for (int b = 0; b < n; ++b) seq[static_cast<std::size_t>(b)] = dark(b, a);
    score += n3();
    for (int b = 0; b < n; ++b) seq[static_cast<std::size_t>(b)] = dark(a, b);
    score += n3();
  }
  // N4: 10 per full 5 % of distance from half dark.
  long darks = 0;
  const long total = static_cast<long>(n) * n;
  for (long k = 0; k < total; ++k) darks += m.dark[static_cast<std::size_t>(k)] ? 1 : 0;
  score += 10 * (std::labs(darks * 200 - total * 100) / (total * 10));
  return score;
}

}  // namespace

QrCode qr_encode(const std::string& text, int mask) {
  QrCode out;
  for (char c : text)
    if (alnum_value(c) < 0) return out;
  const VersionInfo* v = nullptr;
  for (const VersionInfo& cand : kVersions)
    if (static_cast<int>(text.size()) <= cand.alnum_capacity) {
      v = &cand;
      break;
    }
  if (!v || mask > 7) return out;

  // Data bits: mode, count, pairs of characters, terminator, padding.
  const std::size_t data_len = static_cast<std::size_t>(v->data_codewords);
  const std::size_t ec_len = static_cast<std::size_t>(v->ec_codewords);
  std::array<uint8_t, kMaxCodewords> data{};
  std::size_t nbits = 0;
  auto append = [&data, &nbits](int value, int len) {
    for (int i = len - 1; i >= 0; --i, ++nbits)
      if ((value >> i) & 1) data[nbits >> 3] = static_cast<uint8_t>(data[nbits >> 3] | (0x80 >> (nbits & 7)));
  };
  append(0x2, 4);  // alphanumeric
  append(static_cast<int>(text.size()), 9);
  std::size_t i = 0;
  for (; i + 1 < text.size(); i += 2) append(alnum_value(text[i]) * 45 + alnum_value(text[i + 1]), 11);
  if (i < text.size()) append(alnum_value(text[i]), 6);
  const std::size_t capacity_bits = data_len * 8;
  nbits = std::min(nbits + 4, capacity_bits);  // terminator (zero bits)
  std::size_t used = (nbits + 7) / 8;          // then zero bits to the byte
  for (uint8_t pad = 0xEC; used < data_len; pad ^= 0xEC ^ 0x11) data[used++] = pad;
  const Bytes ec = rs_remainder(data.data(), data_len, rs_divisor(ec_len), ec_len);
  for (std::size_t k = 0; k < ec_len; ++k) data[data_len + k] = ec[k];  // one block: no interleaving

  Matrix base(v->size);
  draw_function_patterns(&base, *v);
  draw_codewords(&base, data.data(), data_len + ec_len);

  int best = mask;
  if (best < 0) {
    long best_score = -1;
    for (int k = 0; k < 8; ++k) {  // in place: a mask applied twice is undone
      apply_mask(&base, k);
      draw_format(&base, k);
      const long s = penalty(base);
      apply_mask(&base, k);
      if (best_score < 0 || s < best_score) {
        best_score = s;
        best = k;
      }
    }
  }
  apply_mask(&base, best);
  draw_format(&base, best);
  out.size = v->size;
  out.dark.assign(base.dark.begin(), base.dark.begin() + v->size * v->size);
  out.mask = best;
  return out;
}

}  // namespace beachref::display
