// SPDX-License-Identifier: MIT
//
// A minimal QR code encoder for the panel's address screen: versions 1-2
// (21x21, 25x25 modules), error correction level L, alphanumeric mode
// (digits, A-Z, space and $%*+-./:). Enough for "HTTP://192.168.100.100"
// (URLs' scheme and host are case-insensitive, so upper case works). No
// heap beyond the result, no exceptions; checked against a reference
// encoder in tests/display_ui/test_qr.cpp.
#pragma once

#include <string>
#include <vector>

namespace beachref::display {

struct QrCode {
  int size = 0;              // modules per side (0: not encodable)
  std::vector<bool> dark;    // size * size, row-major, true = dark module
  int mask = -1;             // the mask pattern used (0..7)

  bool at(int x, int y) const { return dark[static_cast<std::size_t>(y * size + x)]; }
};

/// Encodes `text` (alphanumeric characters only) in the smallest version that
/// fits (1 or 2). `mask` -1 picks the mask with the lowest penalty, as the
/// standard asks; 0..7 forces one (tests). size 0 if the text does not fit or
/// has other characters.
QrCode qr_encode(const std::string& text, int mask = -1);

}  // namespace beachref::display
