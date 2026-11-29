# SPDX-License-Identifier: MIT
"""HTTP client for the running simulator (simulator/server.py).

Uses the simulator's /api/cmd endpoint, so the harness can run anywhere that
can reach the server (e.g. Windows for the microphone, with the simulator in
WSL) and every action shows up live on the LED page.
"""

from __future__ import annotations

import json
import urllib.error
import urllib.request


class BoardError(RuntimeError):
    pass


class Board:
    def __init__(self, base_url: str = "http://127.0.0.1:8064", timeout: float = 10.0):
        self.base = base_url.rstrip("/")
        self.timeout = timeout

    def _cmd(self, body: dict) -> dict:
        req = urllib.request.Request(self.base + "/api/cmd", data=json.dumps(body).encode("utf-8"),
                                     headers={"Content-Type": "application/json"})
        try:
            with urllib.request.urlopen(req, timeout=self.timeout) as r:
                return json.loads(r.read())
        except urllib.error.HTTPError as e:
            return json.loads(e.read() or b'{"ok": false, "error": "http error"}')
        except (urllib.error.URLError, OSError) as e:
            raise BoardError(f"simulator not reachable at {self.base}: {e}") from e

    def status(self) -> dict:
        return self._cmd({"cmd": "status"})["status"]

    def state(self) -> dict:
        return self._cmd({"cmd": "state"})["state"]

    def tool(self, name: str, args: dict) -> dict:
        """Runs an LLM tool on the engine; returns the tool result object."""
        return self._cmd({"cmd": "tool", "name": name, "args": args or {}})

    def local_command(self, command_id: str, confidence: float = 1.0) -> dict:
        """Runs a local voice command (prompts/commands.json) without the LLM."""
        return self._cmd({"cmd": "local_command", "id": command_id, "confidence": confidence})

    def set_commentary(self, level: str) -> dict:
        return self._cmd({"cmd": "set_commentary", "level": level})
