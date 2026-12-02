# SPDX-License-Identifier: MIT
"""Anthropic Claude provider (official `anthropic` SDK, Messages API).

- Tools come straight from prompts/tools.json as {name, description,
  input_schema}.
- Claude takes text, not the player's audio: the referee transcribes the clip
  first (Vosk), so `hears_audio` is False. No speech output (the browser /
  harness speaks the reply).
- Default model claude-opus-5-5 at effort "low": short spoken replies, quick
  turns (thinking stays adaptive; it cannot be turned off on this model).
- The server-side refusal fallback is on (`fallbacks: "default"`, beta
  server-side-fallback-2026-07-01): if a model declines, the API re-runs the
  request on a fallback model inside the same call.
- The whole response content (thinking and fallback blocks included) goes back
  into the conversation unchanged, as the API requires.

The SDK is imported lazily so the rest of the harness (and CI) runs without it.
"""

from __future__ import annotations

import json
import time

from llm import Reply, ToolCall

DEFAULT_MODELS = ["claude-opus-5-5"]
DEFAULT_EFFORT = "low"
FALLBACK_BETA = "server-side-fallback-2026-07-01"
MAX_TOKENS = 16000
DEFAULT_TIMEOUT_S = 25
RETRY_DELAY_S = 1.0


def _sdk():
    try:
        import anthropic
    except ImportError as e:  # pragma: no cover - depends on the environment
        raise RuntimeError("anthropic is not installed: pip install -r simulator/voice/requirements.txt") from e
    return anthropic


class AllModelsFailed(RuntimeError):
    pass


class ClaudeConversation:
    def __init__(self, provider: "Claude", system_prompt: str, tools: list[dict]):
        self.p = provider
        self.system = system_prompt
        self.tools = [{"name": t["name"], "description": t["description"], "input_schema": t["parameters"]}
                      for t in tools]
        self.messages: list[dict] = []
        self.model: str | None = None  # chosen on the first request, then fixed

    def _generate(self) -> Reply:
        candidates = [self.model] if self.model else self.p.models
        resp, self.model = self.p.create(candidates, system=self.system, tools=self.tools, messages=self.messages)
        self.messages.append({"role": "assistant", "content": resp.content})  # unchanged
        if resp.stop_reason == "refusal":
            return Reply(text="")  # the referee falls back to the board's announcement
        calls = [ToolCall(name=b.name, args=dict(b.input or {}), id=b.id) for b in resp.content if b.type == "tool_use"]
        text = "".join(b.text for b in resp.content if b.type == "text")
        return Reply(text=text.strip(), calls=calls)

    def send_user(self, text: str, audio_wav: bytes | None = None) -> Reply:
        # audio_wav is ignored: the referee transcribes it first (hears_audio False).
        self.messages.append({"role": "user", "content": text})
        return self._generate()

    def send_tool_results(self, results: list[tuple[ToolCall, dict]]) -> Reply:
        # All results of one turn in a single user message.
        self.messages.append({"role": "user", "content": [
            {"type": "tool_result", "tool_use_id": call.id, "content": json.dumps(result, ensure_ascii=False)}
            for call, result in results]})
        return self._generate()


class Claude:
    hears_audio = False

    def __init__(self, api_key: str | None = None, models: list[str] | None = None, effort: str = DEFAULT_EFFORT,
                 timeout_s: float = DEFAULT_TIMEOUT_S, client=None, sdk=None, log=print):
        self.sdk = sdk or _sdk()  # sdk: tests pass a stand-in with the exception classes
        # api_key None: the SDK reads ANTHROPIC_API_KEY (or an `ant auth login` profile).
        self.client = client or self.sdk.Anthropic(api_key=api_key, timeout=timeout_s, max_retries=0)
        self.models = list(models or DEFAULT_MODELS)
        self.effort = effort
        self.log = log

    def create(self, models: list[str], **kwargs):
        """beta.messages.create with one retry on 5xx / 429, then the next model."""
        a = self.sdk
        problems = []
        for model in models:
            for attempt in (1, 2):
                try:
                    resp = self.client.beta.messages.create(
                        model=model, max_tokens=MAX_TOKENS, output_config={"effort": self.effort},
                        betas=[FALLBACK_BETA], fallbacks="default", **kwargs)
                except a.AuthenticationError as e:
                    raise AllModelsFailed("claude: the API key was refused") from e
                except a.NotFoundError:
                    problems.append(f"{model}: 404")
                    break
                except a.RateLimitError:
                    problems.append(f"{model}: 429")
                    if attempt == 1:
                        self.log(f"  ! {model}: rate limited, retrying...")
                        time.sleep(RETRY_DELAY_S)
                        continue
                    break
                except a.APIStatusError as e:
                    problems.append(f"{model}: {e.status_code}")
                    if e.status_code >= 500 and attempt == 1:
                        self.log(f"  ! {model} busy ({e.status_code}), retrying...")
                        time.sleep(RETRY_DELAY_S)
                        continue
                    break
                except a.APIConnectionError:
                    problems.append(f"{model}: connection")
                    break
                return resp, model
        raise AllModelsFailed("no Claude model answered (" + ", ".join(problems) + ")")

    def start(self, system_prompt: str, tools: list[dict]) -> ClaudeConversation:
        return ClaudeConversation(self, system_prompt, tools)

    def speak(self, text: str, voice: str, style: str):
        return None
