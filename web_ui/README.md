# web_ui — admin page

Mobile-first single-page app for the board's admin page: live score with
+1 / undo / swap / reset, new match with player suggestions, a running-text
box, player list, match history, and (behind the PIN) voice & display
settings, AI provider and key, Wi-Fi, Garmin mapping and PIN management.

Plain HTML/CSS/JS, no build step, no external resources; light and dark
themes. Budget: **< 50 KB gzipped** (it is embedded gzipped in the ESP32 firmware, about 8.5 KB),
checked by `simulator/tests/test_admin_api.py` (currently ~8.5 KB).

It talks only to `/api/v1` ([docs/rest_api.md](../docs/rest_api.md)), so
the same files run on the device (served at `/`) and against the simulator
mock (served at `/admin/`):

```sh
python3 simulator/server.py        # then open http://localhost:8064/admin/
```
