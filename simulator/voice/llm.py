# SPDX-License-Identifier: MIT
"""Provider-neutral LLM interface used by the referee.

A provider starts one short conversation per referee turn; the conversation
sends the player's request (text and/or audio) and tool results, and returns
the model's reply as plain text plus requested tool calls. Concrete
providers: provider_gemini.Gemini (real), provider_fake.FakeProvider (tests).
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Protocol


@dataclass
class ToolCall:
    name: str
    args: dict
    id: str | None = None
    error: str = ""  # unreadable arguments: not run, the model gets this back


@dataclass
class Reply:
    text: str = ""
    calls: list[ToolCall] = field(default_factory=list)


class Conversation(Protocol):
    def send_user(self, text: str, audio_wav: bytes | None = None) -> Reply: ...

    def send_tool_results(self, results: list[tuple[ToolCall, dict]]) -> Reply: ...


class Provider(Protocol):
    def start(self, system_prompt: str, tools: list[dict]) -> Conversation: ...

    def speak(self, text: str, voice: str, style: str) -> tuple[bytes, int] | None:
        """Text-to-speech: (16-bit mono PCM, sample rate) or None if unsupported."""
        ...
