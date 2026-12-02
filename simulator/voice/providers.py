# SPDX-License-Identifier: MIT
"""Which AI referee to use: provider name + model + key -> a Provider (llm.py).

    gemini       GEMINI_API_KEY      hears the audio itself; speech output (TTS)
    openrouter   OPENROUTER_API_KEY  OpenAI-compatible; free models end in ":free"
    openrouter_audio  OPENROUTER_API_KEY  models that hear the clip themselves (no transcript)
    openai       OPENAI_API_KEY      ChatGPT models
    groq         GROQ_API_KEY
    anthropic    ANTHROPIC_API_KEY   Claude

Gemini and openrouter_audio hear the clip itself; the others take text, and
the referee transcribes the clip first (Vosk, on the PC only: the board has
no free speech-to-text, so it needs a provider that hears audio). The
key comes from the admin page (Settings -> AI referee, write-only) or from the
environment / simulator/voice/.env. `model` "" means the provider's defaults;
a model given is tried first, the defaults after it.
"""

from __future__ import annotations

import os

NAMES = ["gemini", "openrouter", "openrouter_audio", "openai", "groq", "anthropic"]
ENV_KEYS = {"gemini": "GEMINI_API_KEY", "openrouter": "OPENROUTER_API_KEY",
            "openrouter_audio": "OPENROUTER_API_KEY", "openai": "OPENAI_API_KEY",
            "groq": "GROQ_API_KEY", "anthropic": "ANTHROPIC_API_KEY"}


def env_key(name: str) -> str | None:
    """The key for `name` from the environment, None if unset or a placeholder."""
    key = os.environ.get(ENV_KEYS.get(name, ""), "")
    if not key and name == "gemini":
        key = os.environ.get("GOOGLE_API_KEY", "")
    return key if key and not key.startswith("your-") else None


def with_defaults(model: str, defaults: list[str]) -> list[str]:
    return ([model] if model else []) + [d for d in defaults if d != model]


def make(name: str, api_key: str, model: str = "", log=print):
    if name == "gemini":
        from provider_gemini import DEFAULT_MODELS, Gemini
        return Gemini(api_key=api_key, models=with_defaults(model, DEFAULT_MODELS), log=log)
    if name in ("openrouter", "openrouter_audio", "openai", "groq"):
        from provider_openai import SERVICES, OpenAICompatible
        return OpenAICompatible(name, api_key, models=with_defaults(model, SERVICES[name]["models"]), log=log)
    if name == "anthropic":
        from provider_anthropic import DEFAULT_MODELS, Claude
        return Claude(api_key=api_key, models=with_defaults(model, DEFAULT_MODELS), log=log)
    raise ValueError(f"unknown AI provider {name!r} (one of {', '.join(NAMES)})")
