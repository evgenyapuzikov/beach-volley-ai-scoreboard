// SPDX-License-Identifier: MIT
//
// Small, portable crypto for the admin PIN: SHA-256 (FIPS 180-4),
// HMAC-SHA256 (RFC 2104) and PBKDF2-HMAC-SHA256 (RFC 8018). Pure C++17, no
// platform headers; verified against published test vectors in
// tests/admin_core. Not constant-time beyond what PIN checking needs (the
// comparison of derived keys is constant-time).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace beachref::admin::crypto {

using Digest = std::array<uint8_t, 32>;

Digest sha256(const uint8_t* data, std::size_t len);
Digest sha256(const std::string& data);
Digest hmac_sha256(const std::string& key, const std::string& message);
/// One 32-byte derived key (dkLen = 32).
Digest pbkdf2_sha256(const std::string& password, const std::string& salt, uint32_t iterations);

std::string to_hex(const uint8_t* data, std::size_t len);
std::string to_hex(const Digest& d);
/// Decodes lower/upper-case hex; returns false on odd length or bad digit.
bool from_hex(const std::string& hex, std::string* out);
/// Unpadded base64url (RFC 4648 §5), for session tokens.
std::string base64url(const uint8_t* data, std::size_t len);
/// Standard padded base64 (RFC 4648 §4), e.g. for frame pixels (atob() in the page).
std::string base64(const uint8_t* data, std::size_t len);
/// Constant-time equality for equal-length strings.
bool equal_ct(const std::string& a, const std::string& b);

}  // namespace beachref::admin::crypto
