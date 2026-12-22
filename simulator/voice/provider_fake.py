# SPDX-License-Identifier: MIT
"""Scripted LLM provider for tests and offline demos (no network, no SDK).

Each conversation pops the next script; a script is a list of Reply objects
returned in order for send_user / send_tool_results. Every request is
recorded so tests can check what the model was shown.
"""

from __future__ import annotations

from llm import Reply, ToolCall


class FakeConversation:
    def __init__(self, provider, system_prompt, tools, script):
        self.provider = provider
        self.system_prompt = system_prompt
        self.tools = tools
        self.script = list(script)
        self.requests: list[dict] = []

    def _next(self) -> Reply:
        item = self.script.pop(0) if self.script else Reply(text="")
        if isinstance(item, Exception):  # scripted network failure
            raise item
        return item

    def send_user(self, text, audio_wav=None):
        self.requests.append({"kind": "user", "text": text, "audio": audio_wav})
        return self._next()

    def send_tool_results(self, results):
        self.requests.append({"kind": "tools", "results": [(c.name, r) for c, r in results]})
        return self._next()


class FakeProvider:
    def __init__(self, scripts: list[list[Reply]] | None = None):
        self.scripts = list(scripts or [])
        self.conversations: list[FakeConversation] = []
        self.spoken: list[str] = []

    def add(self, *replies: Reply) -> None:
        self.scripts.append(list(replies))

    def start(self, system_prompt, tools):
        script = self.scripts.pop(0) if self.scripts else []
        conv = FakeConversation(self, system_prompt, tools, script)
        self.conversations.append(conv)
        return conv

    def speak(self, text, voice, style):
        self.spoken.append(text)
        return None


def call(name: str, **args) -> ToolCall:
    return ToolCall(name=name, args=args)
