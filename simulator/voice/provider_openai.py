# SPDX-License-Identifier: MIT
"""OpenAI-compatible Chat Completions providers: OpenRouter, OpenAI (ChatGPT), Groq.

One HTTP client (urllib, no SDK) for every service that speaks
POST {base}/chat/completions with `tools` (function calling):

    openrouter        https://openrouter.ai/api/v1   OPENROUTER_API_KEY (free models end in ":free")
    openrouter_audio  the same, models that hear audio (the clip is sent as input_audio)
    openai            https://api.openai.com/v1      OPENAI_API_KEY
    groq              https://api.groq.com/openai/v1 GROQ_API_KEY

Most of these models take text, not the player's audio: the referee
transcribes the clip first (Vosk, local_asr.Recognizer.transcribe), so
`hears_audio` is False. openrouter_audio sends the clip itself, like Gemini:
no speech-to-text step, which is what the board can use (Vosk does not run on
an ESP32).
No speech output either: the browser (or the desktop harness's local voice)
speaks the reply.

Resilience as for Gemini: a timeout per request, one retry on 5xx / 429, then
the next model in the list; a conversation sticks to the model that answered
first, and that model is tried first next time.
"""

from __future__ import annotations

import base64
import json
import time
import urllib.error
import urllib.request

from llm import Reply, ToolCall

SERVICES = {
    "openrouter": {
        "base": "https://openrouter.ai/api/v1",
        "env": "OPENROUTER_API_KEY",
        # The free router picks a free model; the others are free tool-capable
        # fallbacks (OpenRouter's /models list, "tools" in supported_parameters).
        "models": ["openrouter/free", "google/gemma-4-31b-it:free", "nvidia/nemotron-3.5-lightning:free"],
    },
    "openrouter_audio": {
        "base": "https://openrouter.ai/api/v1",
        "env": "OPENROUTER_API_KEY",
        # Audio input + tools; the only free one when this was written. Cheap
        # paid ones (e.g. google/gemini-2.5-flash-lite) can be set as the model.
        # OpenRouter answers 402 to audio on an account below $0.50 balance,
        # free model or not.
        "models": ["nvidia/nemotron-3-nano-omni-30b-a3b-reasoning:free"],
        "audio": True,
    },
    "openai": {"base": "https://api.openai.com/v1", "env": "OPENAI_API_KEY", "models": ["gpt-6-luna"]},
    "groq": {"base": "https://api.groq.com/openai/v1", "env": "GROQ_API_KEY", "models": ["openai/gpt-oss-120b"]},
}
DEFAULT_TIMEOUT_S = 25
RETRY_DELAY_S = 1.0


class AllModelsFailed(RuntimeError):
    pass


def tool_specs(tools: list[dict]) -> list[dict]:
    """prompts/tools.json entries as Chat Completions `tools`."""
    return [{"type": "function", "function": {"name": t["name"], "description": t["description"],
                                              "parameters": t["parameters"]}} for t in tools]


class OpenAIConversation:
    def __init__(self, provider: "OpenAICompatible", system_prompt: str, tools: list[dict]):
        self.p = provider
        self.tools = tool_specs(tools)
        self.messages: list[dict] = [{"role": "system", "content": system_prompt}]
        self.model: str | None = None  # chosen on the first request, then fixed

    def _generate(self) -> Reply:
        candidates = [self.model] if self.model else self.p.models
        data, self.model = self.p.complete(candidates, {"messages": self.messages, "tools": self.tools,
                                                        "tool_choice": "auto", "temperature": 0.4})
        choices = data.get("choices") or []
        if not choices:
            return Reply(text="")
        msg = choices[0].get("message") or {}
        calls = []
        for tc in msg.get("tool_calls") or []:
            fn = tc.get("function") or {}
            try:
                args = json.loads(fn.get("arguments") or "{}")
            except json.JSONDecodeError:
                args = None
            # Not run without its arguments (a cut-off "start_match" would start
            # a default match): the model gets the error and can try again.
            error = "" if isinstance(args, dict) else "the arguments are not a valid JSON object"
            calls.append(ToolCall(name=fn.get("name", ""), args={} if error else args, id=tc.get("id"),
                                  error=error))
        # Keep the assistant turn as sent (tool_calls with their ids) for the next request.
        kept = {"role": "assistant", "content": msg.get("content") or ""}
        if msg.get("tool_calls"):
            kept["tool_calls"] = msg["tool_calls"]
        self.messages.append(kept)
        return Reply(text=(msg.get("content") or "").strip(), calls=calls)

    def send_user(self, text: str, audio_wav: bytes | None = None) -> Reply:
        if audio_wav and self.p.hears_audio:
            # The clip itself (16 kHz mono WAV, base64), next to the board status.
            self.messages.append({"role": "user", "content": [
                {"type": "text", "text": text},
                {"type": "input_audio", "input_audio": {"data": base64.b64encode(audio_wav).decode("ascii"),
                                                        "format": "wav"}}]})
        else:
            # Text-only models: the referee transcribed the clip already.
            self.messages.append({"role": "user", "content": text})
        return self._generate()

    def send_tool_results(self, results: list[tuple[ToolCall, dict]]) -> Reply:
        for call, result in results:
            self.messages.append({"role": "tool", "tool_call_id": call.id or call.name,
                                  "content": json.dumps(result, ensure_ascii=False)})
        return self._generate()


class OpenAICompatible:

    def __init__(self, service: str, api_key: str, models: list[str] | None = None,
                 timeout_s: float = DEFAULT_TIMEOUT_S, base_url: str | None = None, opener=None, log=print):
        if service not in SERVICES:
            raise ValueError(f"unknown service {service!r} (one of {', '.join(SERVICES)})")
        spec = SERVICES[service]
        self.service = service
        self.base = (base_url or spec["base"]).rstrip("/")
        self.api_key = api_key
        self.models = list(models or spec["models"])
        self.timeout_s = timeout_s
        self.hears_audio = bool(spec.get("audio", False))
        self.open = opener or urllib.request.urlopen
        self.log = log

    def _post(self, body: dict) -> dict:
        headers = {"Authorization": f"Bearer {self.api_key}", "Content-Type": "application/json"}
        if self.service.startswith("openrouter"):
            headers["X-Title"] = "BeachRef"  # app name on OpenRouter's dashboard (no personal data)
        req = urllib.request.Request(self.base + "/chat/completions", data=json.dumps(body).encode("utf-8"),
                                     headers=headers, method="POST")
        with self.open(req, timeout=self.timeout_s) as resp:
            return json.loads(resp.read().decode("utf-8"))

    def complete(self, models: list[str], body: dict) -> tuple[dict, str]:
        """chat/completions with retry + fallback; returns (response JSON, model used)."""
        problems = []
        for model in models:
            for attempt in (1, 2):
                try:
                    data = self._post({**body, "model": model})
                except urllib.error.HTTPError as e:
                    problems.append(f"{model}: {e.code}")
                    if e.code in (401, 403):
                        raise AllModelsFailed(f"{self.service}: the API key was refused ({e.code})") from e
                    if e.code == 402:  # OpenRouter: audio input needs credit even on free models
                        raise AllModelsFailed(f"{self.service}: the account needs credit for this request (402)"
                                              + (" - OpenRouter asks for a balance of at least $0.50 for audio"
                                                 if self.hears_audio else "")) from e
                    if (e.code >= 500 or e.code == 429) and attempt == 1:
                        self.log(f"  ! {model} busy ({e.code}), retrying...")
                        time.sleep(RETRY_DELAY_S)
                        continue
                    break
                except (urllib.error.URLError, TimeoutError, OSError) as e:
                    problems.append(f"{model}: {type(e).__name__}")
                    break
                if isinstance(data, dict) and data.get("error"):  # some routers answer 200 with an error
                    problems.append(f"{model}: {data['error'].get('code', 'error')}")
                    break
                self._prefer(model)
                return data, model
            if len(models) > 1 and model != models[-1]:
                self.log(f"  ! {model} unavailable, trying the next model")
        raise AllModelsFailed(f"no {self.service} model answered (" + ", ".join(problems) + ")")

    def _prefer(self, model: str) -> None:
        if model in self.models and self.models[0] != model:
            self.models.remove(model)
            self.models.insert(0, model)

    def start(self, system_prompt: str, tools: list[dict]) -> OpenAIConversation:
        return OpenAIConversation(self, system_prompt, tools)

    def speak(self, text: str, voice: str, style: str):
        return None  # no speech output: the browser / harness speaks the reply
