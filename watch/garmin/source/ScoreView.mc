// SPDX-License-Identifier: MIT
//
// Score screen for a 176x176 black/white Instinct-style display with the
// round subscreen at the top right:
//
//   SET 2  1-0     ( SERVE )     circle: who serves (US / THEM) and the
//   ONLINE         (  US   )     player number, "WON"/"LOST" at the end
//                  (  #2   )
//     12   :   10                big scores (56 px digits): the wearer's team on the left
//   ---------------------
//      SET PT US                 status: error > timeout > break > match > milestones
//
// Instinct 2 font heights (line boxes): XTINY 23, SMALL 24, NUMBER_THAI_HOT 56.
//
// Everything comes from the board's state (BoardClient.state).

import Toybox.Activity;
import Toybox.Graphics;
import Toybox.Lang;
import Toybox.System;
import Toybox.WatchUi;

class ScoreView extends WatchUi.View {
    private var _client as BoardClient;
    private var _recorder as Recorder;

    function initialize(client as BoardClient, recorder as Recorder) {
        View.initialize();
        _client = client;
        _recorder = recorder;
    }

    function onUpdate(dc as Graphics.Dc) as Void {
        dc.setColor(Graphics.COLOR_WHITE, Graphics.COLOR_BLACK);
        dc.clear();
        var s = _client.state;
        var us = _client.myTeam();
        var them = us.equals("A") ? "B" : "A";

        drawCircle(dc, s, us);
        drawHeader(dc, s, us, them);
        if (s == null) {
            drawCentered(dc, 100, Graphics.FONT_SMALL, _client.status == BoardClient.NO_URL ? "SET URL" : "CONNECTING");
            drawCentered(dc, 128, Graphics.FONT_XTINY, _client.status == BoardClient.NO_URL ? "in Connect IQ app" : "");
            return;
        }
        drawScores(dc, s, us, them);
        drawStatus(dc, s, us);
    }

    // ---- Parts ---------------------------------------------------------------------

    //! The round window: who serves next. Falls back to the top-right corner
    //! on devices without a subscreen.
    private function drawCircle(dc as Graphics.Dc, s as Dictionary?, us as String) as Void {
        var box = WatchUi.getSubscreen();
        var cx = dc.getWidth() - 32;
        var cy = 32;
        if (box != null) {
            cx = (box.x as Number) + (box.width as Number) / 2;
            cy = (box.y as Number) + (box.height as Number) / 2;
        }
        if (s == null) {
            return;
        }
        var win = s["win"];
        if (win instanceof String) {
            drawAt(dc, cx, cy, Graphics.FONT_SMALL, win.equals(us) ? "WON" : "LOST");
            return;
        }
        var srv = s["srv"];
        drawAt(dc, cx, cy - 18, Graphics.FONT_XTINY, "SERVE");
        drawAt(dc, cx, cy, Graphics.FONT_SMALL, (srv instanceof String && srv.equals(us)) ? "US" : "THEM");
        var p = s["p"];
        if (p instanceof Number && p > 0) {
            drawAt(dc, cx, cy + 18, Graphics.FONT_XTINY, "#" + p.toString());
        }
    }

    //! Top left: set number, sets won (us first), connection state.
    private function drawHeader(dc as Graphics.Dc, s as Dictionary?, us as String, them as String) as Void {
        var x = 60;  // centre of the area left of the circle
        if (s != null) {
            drawAt(dc, x, 18, Graphics.FONT_XTINY, "SET " + num(s, "set").toString() + "  " +
                   num(s, "s" + us.toLower()).toString() + "-" + num(s, "s" + them.toLower()).toString());
        }
        // Second line: the time of day when all is well, otherwise the problem.
        var st = _client.status;
        var fine = st == BoardClient.ONLINE || st == BoardClient.LOCAL ||
                   (st == BoardClient.SYNCING && _client.pending() == 0);
        drawAt(dc, x, 42, Graphics.FONT_XTINY, fine ? clock() : statusText());
    }

    //! Big scores, the wearer's team on the left.
    private function drawScores(dc as Graphics.Dc, s as Dictionary, us as String, them as String) as Void {
        var w = dc.getWidth();
        var left = w / 4 + 2;
        var right = w * 3 / 4 - 2;
        var y = 102;  // below the circle (it ends at y 63)
        drawAt(dc, left, y, Graphics.FONT_NUMBER_THAI_HOT, num(s, us.toLower()).toString());
        drawAt(dc, w / 2, y, Graphics.FONT_MEDIUM, ":");
        drawAt(dc, right, y, Graphics.FONT_NUMBER_THAI_HOT, num(s, them.toLower()).toString());
    }

    //! Bottom line: the most important thing right now.
    private function drawStatus(dc as Graphics.Dc, s as Dictionary, us as String) as Void {
        var w = dc.getWidth();
        dc.drawLine(24, 145, w - 24, 145);
        var text = "";
        var err = _client.error;
        var tl = _client.timeoutLeft();
        var bt = _client.breakLeft();
        if (err != null) {
            text = err;
        } else if (tl != null) {
            text = "TIMEOUT " + tl.toString();
        } else if (bt != null) {
            text = "BREAK " + duration(bt);
        } else if (s["win"] instanceof String) {
            text = "MATCH OVER";
        } else if (s["mp"] instanceof String) {
            text = "MATCH PT " + who(s["mp"] as String, us);
        } else if (s["sp"] instanceof String) {
            text = "SET PT " + who(s["sp"] as String, us);
        } else if (s["sw"] == true) {
            text = "SWITCH SIDES";
        } else {
            // Nothing urgent: heart rate (while recording) and the match time.
            var parts = [] as Array<String>;
            if (_recorder.isActive()) {
                var hr = _recorder.isRecording() ? heartRate() : "PAUSED";
                if (hr.length() > 0) {
                    parts.add(hr);
                }
            }
            var el = _client.elapsed();
            if (el != null) {
                parts.add(duration(el));
            }
            text = parts.size() == 2 ? parts[0] + "  " + parts[1] : (parts.size() == 1 ? parts[0] : "");
        }
        drawCentered(dc, 159, Graphics.FONT_XTINY, text);
    }

    // ---- Helpers ------------------------------------------------------------------

    private function statusText() as String {
        var n = _client.pending();
        switch (_client.status) {
            case BoardClient.NO_URL: return "NO URL";
            case BoardClient.TOKEN: return "BAD TOKEN";
            case BoardClient.LOCAL: return "LOCAL";
            case BoardClient.OFFLINE: return n > 0 ? "OFFLINE +" + n.toString() : "OFFLINE";
            case BoardClient.SYNCING: return n > 0 ? "SENDING " + n.toString() : "SYNC";
            default: return "ONLINE";
        }
    }

    //! Time of day, "14:05" (or "2:05" in 12-hour mode).
    private function clock() as String {
        var t = System.getClockTime();
        var h = t.hour;
        if (!System.getDeviceSettings().is24Hour) {
            h = h % 12 == 0 ? 12 : h % 12;
        }
        return h.toString() + ":" + t.min.format("%02d");
    }

    //! Match time: "25:13", or "1:02:45" from an hour on.
    private function duration(seconds as Number) as String {
        var h = seconds / 3600;
        var m = (seconds % 3600) / 60;
        var s = (seconds % 60).format("%02d");
        return h > 0 ? h.toString() + ":" + m.format("%02d") + ":" + s : m.toString() + ":" + s;
    }

    //! "HR 128" while recording (empty until the sensor has a reading).
    private function heartRate() as String {
        var info = Activity.getActivityInfo();
        var hr = info != null ? info.currentHeartRate : null;
        return hr != null ? "HR " + hr.toString() : "";
    }

    private function who(teams as String, us as String) as String {
        if (teams.length() > 1) {
            return "BOTH";
        }
        return teams.equals(us) ? "US" : "THEM";
    }

    private function num(s as Dictionary, key as String) as Number {
        var v = s[key];
        return v instanceof Number ? v : 0;
    }

    private function drawAt(dc as Graphics.Dc, x as Number, y as Number, font as Graphics.FontType, text as String) as Void {
        dc.drawText(x, y, font, text, Graphics.TEXT_JUSTIFY_CENTER | Graphics.TEXT_JUSTIFY_VCENTER);
    }

    private function drawCentered(dc as Graphics.Dc, y as Number, font as Graphics.FontType, text as String) as Void {
        drawAt(dc, dc.getWidth() / 2, y, font, text);
    }
}
