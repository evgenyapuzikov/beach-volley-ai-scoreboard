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
//      SET PT US                 status: error > timeout > match > milestones
//
// Instinct 2 font heights (line boxes): XTINY 23, SMALL 24, NUMBER_THAI_HOT 56.
//
// Everything comes from the board's state (BoardClient.state).

import Toybox.Graphics;
import Toybox.Lang;
import Toybox.WatchUi;

class ScoreView extends WatchUi.View {
    private var _client as BoardClient;

    function initialize(client as BoardClient) {
        View.initialize();
        _client = client;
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
        drawAt(dc, x, 42, Graphics.FONT_XTINY, statusText());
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
        if (err != null) {
            text = err;
        } else if (tl != null) {
            text = "TIMEOUT " + tl.toString();
        } else if (s["win"] instanceof String) {
            text = "MATCH OVER";
        } else if (s["mp"] instanceof String) {
            text = "MATCH PT " + who(s["mp"] as String, us);
        } else if (s["sp"] instanceof String) {
            text = "SET PT " + who(s["sp"] as String, us);
        } else if (s["sw"] == true) {
            text = "SWITCH SIDES";
        }
        drawCentered(dc, 159, Graphics.FONT_XTINY, text);
    }

    // ---- Helpers ------------------------------------------------------------------

    private function statusText() as String {
        var n = _client.pending();
        switch (_client.status) {
            case BoardClient.NO_URL: return "NO URL";
            case BoardClient.TOKEN: return "BAD TOKEN";
            case BoardClient.OFFLINE: return n > 0 ? "OFFLINE +" + n.toString() : "OFFLINE";
            case BoardClient.SYNCING: return n > 0 ? "SENDING " + n.toString() : "SYNC";
            default: return "ONLINE";
        }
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
