# SPDX-License-Identifier: MIT
"""Google Gemini provider (google-genai SDK, generate_content API).

- Tools are declared straight from prompts/tools.json via
  FunctionDeclaration(parameters_json_schema=...).
- The player's audio is sent inline as WAV; the model hears it directly
  (no separate speech-to-text step).
- The model's own Content objects are appended to the conversation unchanged,
  so function-call parts keep any thought signatures the API requires.
- Speech: a Gemini TTS model with a prebuilt voice; returns 24 kHz 16-bit
  mono PCM.

Resilience (Gemini models are regularly overloaded): every request has a
timeout; 5xx errors are retried once; then the next model in the list is
tried. A conversation sticks to the model that answered its first request,
because tool-call state (thought signatures) does not carry across models.
The model that worked is tried first next time.

Model names change often: defaults are overridable with --model/--tts-model
(comma-separated lists). The SDK is imported lazily so the rest of the
harness (and CI) runs without it.
"""

from __future__ import annotations

import time

from llm import Reply, ToolCall

# Flash-Lite first: ~1 s per request and plenty for short tool-calling turns.
DEFAULT_MODELS = ["gemini-3.5-flash-lite", "gemini-flash-lite-latest", "gemini-3.8-flash"]
DEFAULT_TTS_MODELS = ["gemini-3.8-flash-lite-tts", "gemini-3.8-flash-tts"]
DEFAULT_TIMEOUT_S = 25
TTS_SAMPLE_RATE = 24000
RETRY_DELAY_S = 1.0


def _sdk():
    try:
        from google import genai
        from google.genai import errors, types
    except ImportError as e:  # pragma: no cover - depends on the environment
        raise RuntimeError("google-genai is not installed: pip install -r simulator/voice/requirements.txt") from e
    return genai, errors, types


class AllModelsFailed(RuntimeError):
    pass


class GeminiConversation:
    def __init__(self, gemini: "Gemini", system_prompt: str, tools: list[dict]):
        self.g = gemini
        types = gemini.types
        decls = [types.FunctionDeclaration(name=t["name"], description=t["description"],
                                           parameters_json_schema=t["parameters"]) for t in tools]
        self.config = types.GenerateContentConfig(
            system_instruction=system_prompt,
            tools=[types.Tool(function_declarations=decls)],
            temperature=0.4,
        )
        self.contents: list = []
        self.model: str | None = None  # chosen on the first request, then fixed

    def _generate(self) -> Reply:
        candidates = [self.model] if self.model else self.g.models
        resp, self.model = self.g.generate(candidates, contents=self.contents, config=self.config)
        if not resp.candidates or resp.candidates[0].content is None:
            return Reply(text="")
        content = resp.candidates[0].content
        self.contents.append(content)  # unchanged: keeps function-call thought signatures
        calls, texts = [], []
        for part in content.parts or []:
            fc = getattr(part, "function_call", None)
            if fc:
                calls.append(ToolCall(name=fc.name, args=dict(fc.args or {}), id=getattr(fc, "id", None)))
            elif getattr(part, "text", None) and not getattr(part, "thought", False):
                texts.append(part.text)
        return Reply(text="".join(texts), calls=calls)

    def send_user(self, text: str, audio_wav: bytes | None = None) -> Reply:
        types = self.g.types
        parts = [types.Part.from_text(text=text)]
        if audio_wav:
            parts.append(types.Part.from_bytes(data=audio_wav, mime_type="audio/wav"))
        self.contents.append(types.Content(role="user", parts=parts))
        return self._generate()

    def send_tool_results(self, results: list[tuple[ToolCall, dict]]) -> Reply:
        types = self.g.types
        parts = [types.Part(function_response=types.FunctionResponse(id=call.id, name=call.name, response=result))
                 for call, result in results]
        self.contents.append(types.Content(role="user", parts=parts))
        return self._generate()


class Gemini:
    hears_audio = True  # the clip goes to the model as audio (no separate speech to text)

    def __init__(self, api_key: str | None = None, models: list[str] | None = None,
                 tts_models: list[str] | None = None, timeout_s: float = DEFAULT_TIMEOUT_S,
                 client=None, log=print):
        genai, self.errors, self.types = _sdk()
        self.client = client or genai.Client(
            api_key=api_key, http_options=self.types.HttpOptions(timeout=int(timeout_s * 1000)))
        self.models = list(models or DEFAULT_MODELS)
        self.tts_models = list(tts_models or DEFAULT_TTS_MODELS)
        self.log = log

    def generate(self, models: list[str], **kwargs):
        """generate_content with retry + fallback; returns (response, model used)."""
        problems = []
        for model in models:
            for attempt in (1, 2):
                try:
                    resp = self.client.models.generate_content(model=model, **kwargs)
                except self.errors.ServerError as e:  # 500/503/504: busy or timed out
                    problems.append(f"{model}: {e.code}")
                    if attempt == 1:
                        self.log(f"  ! {model} busy ({e.code}), retrying...")
                        time.sleep(RETRY_DELAY_S)
                        continue
                    break
                except self.errors.ClientError as e:  # 404 unknown model, 429 quota, ...
                    problems.append(f"{model}: {e.code}")
                    if e.code == 429:
                        self.log(f"  ! {model}: quota/rate limit (429)")
                    break
                self._prefer(models, model)
                return resp, model
            if len(models) > 1 and model != models[-1]:
                self.log(f"  ! {model} unavailable, trying the next model")
        raise AllModelsFailed("no Gemini model answered (" + ", ".join(problems) + ")")

    def _prefer(self, models: list[str], model: str) -> None:
        for lst in (self.models, self.tts_models):
            if models is lst and lst[0] != model:
                lst.remove(model)
                lst.insert(0, model)

    def start(self, system_prompt: str, tools: list[dict]) -> GeminiConversation:
        return GeminiConversation(self, system_prompt, tools)

    def speak(self, text: str, voice: str, style: str) -> tuple[bytes, int] | None:
        types = self.types
        config = types.GenerateContentConfig(
            response_modalities=["AUDIO"],
            speech_config=types.SpeechConfig(voice_config=types.VoiceConfig(
                prebuilt_voice_config=types.PrebuiltVoiceConfig(voice_name=voice))),
        )
        resp, _ = self.generate(self.tts_models, contents=f"{style} {text}", config=config)
        for part in resp.candidates[0].content.parts or []:
            data = getattr(getattr(part, "inline_data", None), "data", None)
            if data:
                return bytes(data), TTS_SAMPLE_RATE
        return None
