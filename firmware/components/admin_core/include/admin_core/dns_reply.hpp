// SPDX-License-Identifier: MIT
//
// Captive-portal DNS: while the setup hotspot is on, the board answers every
// name with its own address, so a phone's "sign in to network" check (and any
// page it opens) lands on the admin page. This is the packet logic only; the
// UDP socket lives in web_admin.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace beachref::admin {

/// Builds the reply to DNS query `query`. A (and ANY) questions in class IN
/// get one A record with `ipv4` (TTL 60 s); other types (AAAA, ...) get an
/// empty NOERROR answer. Returns false for anything that is not a single
/// standard query (no reply is sent).
bool captive_dns_reply(const uint8_t* query, std::size_t len, const std::array<uint8_t, 4>& ipv4,
                       std::vector<uint8_t>* reply);

}  // namespace beachref::admin
