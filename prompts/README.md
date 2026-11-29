# prompts

Everything the voice referee's LLM is told, as plain files, so it can be
tuned without touching code:

| File | Purpose |
|---|---|
| [`tools.json`](tools.json) | The LLM tool contract (JSON Schema). Single source of truth: sent to the LLM, embedded in firmware, checked against the C++ `voice::ToolDispatcher` by `tests/voice_core`. |
| [`system_prompt.md`](system_prompt.md) | Hard rules shared by every persona: the engine is the only score source, tools only, follow the commentary instruction, short spoken English. Placeholders: `{team_a}`, `{team_b}`, `{language}`, `{persona_style}`. |
| [`personas/*.json`](personas) | Referee characters: `style` (tone), TTS `voice` + `tts_style`, `default_commentary`, `banter_examples`. Listed in the admin page's persona picker. |

Used by the desktop harness ([simulator/voice/](../simulator/voice/README.md));
the firmware will embed the same files in Phase 4.
