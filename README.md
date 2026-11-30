# BeachRef — AI Beach Volleyball Scoreboard

[![CI](https://github.com/evgenyapuzikov/beach-volley-ai-scoreboard/actions/workflows/ci.yml/badge.svg)](https://github.com/evgenyapuzikov/beach-volley-ai-scoreboard/actions/workflows/ci.yml)

A portable, sunlight-readable (64×32 outdoor P5 LED), battery-powered,
voice-controlled beach volleyball scoreboard built on the Waveshare
ESP32-S3-RGB-Matrix board. A deterministic C++17 match engine keeps the score;
an LLM voice referee only talks to it through tool calls.

See [CLAUDE.md](CLAUDE.md) for the full specification, hardware notes and
architectural invariants.

## Status

| Phase | Scope | State |
|---|---|---|
| 1 | `match_engine` + native unit tests + CI | ✅ done |
| 2 | `display_ui` (`ICanvas`) + 64×32 simulator | ✅ done |
| 3 | Web admin UI + desktop voice harness | ✅ done |
| 4 | ESP-IDF firmware skeleton (compile-only) | planned |

## Build & test (host, no hardware needed)

Requires CMake ≥ 3.16 and a C++17 compiler (GCC, Clang, AppleClang or MSVC).
GoogleTest is fetched automatically if not installed.

```sh
cmake -S . -B build -DBEACHREF_WARNINGS_AS_ERRORS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure   # add -C Debug on MSVC
```

Options: `BEACHREF_BUILD_TESTS` (ON), `BEACHREF_WARNINGS_AS_ERRORS` (OFF),
`BEACHREF_SANITIZERS` (OFF, ASan+UBSan on GCC/Clang).

## Layout

```text
firmware/components/match_engine/  rules, rotation, side switches, undo, JSON (pure C++17)
firmware/components/display_ui/    64x32 layout, fonts, banners via ICanvas (pure C++17)
firmware/components/voice_core/    LLM tool dispatch + commentary policy (pure C++17)
firmware/components/voice_agent/   wake word, audio, LLM transport (Phase 4)
firmware/components/web_admin/     captive portal, REST, Garmin webhook
firmware/main/                     ESP32-S3 + HUB75 1/8-scan glue (Phase 4)
simulator/                         browser LED simulator: python3 simulator/server.py
simulator/voice/                   desktop voice harness (Gemini, laptop mic): see its README
deploy/                            cloud demo: Docker image + Caddy (HTTPS, password), docs/deploy.md
prompts/tools.json                 the LLM tool contract (single source of truth)
web_ui/                            admin SPA (mobile, < 50 KB gzipped): simulator/ serves it at /admin/
tests/                             native GoogleTest suites
docs/                              rules/API docs, schemas, wiring
```

Engine rules and API: [docs/match_engine.md](docs/match_engine.md). Admin REST API: [docs/rest_api.md](docs/rest_api.md). Hardware assembly: [docs/assembly.md](docs/assembly.md). Display layout and API: [docs/display_ui.md](docs/display_ui.md). Cloud demo with voice: [docs/deploy.md](docs/deploy.md).

## License

MIT — see [LICENSE](LICENSE).
