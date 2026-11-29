// SPDX-License-Identifier: MIT
//
// beachref_sim — reads JSON command lines on stdin, writes one JSON response
// line per command on stdout. See session.hpp for the protocol. Driven by
// simulator/server.py, or by hand:
//   echo '{"cmd":"add_point","team":"A"}' | beachref_sim
#include <chrono>
#include <cstdio>
#include <iostream>
#include <string>

#include "session.hpp"

int main() {
  const auto t0 = std::chrono::steady_clock::now();
  beachref::sim::Session session;
  std::string line;
  while (std::getline(std::cin, line)) {
    if (line.find_first_not_of(" \t\r") == std::string::npos) continue;  // blank line
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - t0)
                             .count();
    std::cout << session.handle(line, static_cast<uint64_t>(elapsed)) << '\n' << std::flush;
    if (session.quit_requested()) break;
  }
  return 0;
}
