# voice_core

Pure C++17 voice-referee logic shared by the device and the desktop harness:
`voice::ToolDispatcher` executes the LLM tool contract
([`prompts/tools.json`](../../../prompts/tools.json)) on `MatchEngine`, and
`voice::CommentaryPolicy` decides when the referee may speak and joke. No
platform headers. See [docs/voice_core.md](../../../docs/voice_core.md).
