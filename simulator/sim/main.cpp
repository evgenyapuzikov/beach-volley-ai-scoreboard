// SPDX-License-Identifier: MIT
//
// beachref_sim — reads JSON command lines on stdin, writes one JSON response
// line per command on stdout. See session.hpp for the protocol. Driven by
// simulator/server.py, or by hand:
//   echo '{"cmd":"add_point","team":"A"}' | beachref_sim
//
// Options:
//   --state FILE   keep the admin state (PIN hash, settings, Wi-Fi list,
//                  players, history, the match in progress) in FILE across
//                  runs; secrets (LLM key,
//                  Wi-Fi passwords) are never written. Default: memory only.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>

#include "session.hpp"

int main(int argc, char** argv) {
  std::unique_ptr<beachref::sim::FileStore> store;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--state") == 0 && i + 1 < argc) {
      store = std::make_unique<beachref::sim::FileStore>(argv[++i]);
    } else {
      std::fprintf(stderr, "usage: beachref_sim [--state FILE]\n");
      return 2;
    }
  }

  const auto t0 = std::chrono::steady_clock::now();
  beachref::sim::Session session(store.get());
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
