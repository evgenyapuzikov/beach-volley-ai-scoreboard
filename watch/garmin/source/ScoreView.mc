// SPDX-License-Identifier: MIT
//
// Score screen. Two layouts, both computed from the screen size:
//
// Instinct style (a round subscreen at the top right: Instinct 2 / 3 Solar;
// the Instinct 3 AMOLED has none and uses the colour layout), designed on
// 176x176 and scaled:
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
// Colour, no subscreen (fenix 6 / 7, Enduro 3, Instinct 3 AMOLED, Venu 4 round;
// Venu X1 rectangular):
//
//          SET 2  1-0
//            14:05
//       12    :    10
//    SERVE #2              under the serving team's score
//     -----------------
//        SET PT US         alerts in yellow on colour screens
//
// Colour is used on screens wider than 176 px (all the black/white models
// are 176 px or less).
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

    //! The client asks "Next set: serve" only while this screen shows.
    function onShow() as Void {
        _client.scoreShown = true;
    }

    function onHide() as Void {
        _client.scoreShown = false;
    }

    function onUpdate(dc as Graphics.Dc) as Void {
        dc.setColor(Graphics.COLOR_WHITE, Graphics.COLOR_BLACK);
        dc.clear();
        var s = _client.state;
        var us = _client.myTeam();
        var them = us.equals("A") ? "B" : "A";
        var round = subscreen() == null;

        if (round) {
            drawRoundHeader(dc, s, us, them);
        } else {
            drawCircle(dc, s, us);
            drawHeader(dc, s, us, them);
        }
        if (s == null) {
            drawCentered(dc, sy(dc, 100), Graphics.FONT_SMALL, _client.status == BoardClient.NO_URL ? Tr.t("SET URL") : Tr.t("CONNECTING"));
            drawCentered(dc, sy(dc, 128), Graphics.FONT_XTINY, _client.status == BoardClient.NO_URL ? Tr.t("in Connect IQ app") : "");
            return;
        }
        drawScores(dc, s, us, them, round);
        if (round) {
            drawServeRound(dc, s, us);
        }
        drawStatus(dc, s, us, round);
    }

    // ---- Parts ---------------------------------------------------------------------

    //! The round window: who serves next. Falls back to the top-right corner
    //! on devices without a subscreen.
    private function drawCircle(dc as Graphics.Dc, s as Dictionary?, us as String) as Void {
        var box = subscreen();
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
            var result = win.equals(us) ? Tr.t("WON") : Tr.t("LOST");
            drawAt(dc, cx, cy, fit(dc, result, Graphics.FONT_SMALL, circleWidth(box)), result);
            return;
        }
        var srv = s["srv"];
        var step = sy(dc, 18);
        var inverted = _client.sideOutShown();  // the serve just changed teams
        if (inverted) {
            dc.setColor(Graphics.COLOR_WHITE, Graphics.COLOR_TRANSPARENT);
            dc.fillCircle(cx, cy, box != null ? (box.width as Number) / 2 : 30);
            dc.setColor(Graphics.COLOR_BLACK, Graphics.COLOR_TRANSPARENT);
        }
        // The top of the window is narrow: a translation ("ПОДАЧА") may not
        // fit there, a shorter word does (in English "SERVE" always shows).
        var label = Tr.t("SERVE");
        if (!label.equals("SERVE") && dc.getTextWidthInPixels(label, Graphics.FONT_XTINY) > circleWidth(box) * 3 / 4) {
            label = Tr.t("BALL");
        }
        drawAt(dc, cx, cy - step, Graphics.FONT_XTINY, label);
        var side = (srv instanceof String && srv.equals(us)) ? Tr.t("US") : Tr.t("THEM");
        drawAt(dc, cx, cy, fit(dc, side, Graphics.FONT_SMALL, circleWidth(box)), side);
        var p = s["p"];
        if (p instanceof Number && p > 0) {
            drawAt(dc, cx, cy + step, Graphics.FONT_XTINY, "#" + p.toString());
        }
        if (inverted) {
            dc.setColor(Graphics.COLOR_WHITE, Graphics.COLOR_TRANSPARENT);
        }
    }

    // The Instinct 2 / 2X / 3 Solar draw no round layout (monkey.jungle).
    (:subscreen)
    private function drawRoundHeader(dc as Graphics.Dc, s as Dictionary?, us as String, them as String) as Void {
    }

    (:subscreen)
    private function drawServeRound(dc as Graphics.Dc, s as Dictionary, us as String) as Void {
    }

    //! Round screens: set and sets won, then the clock or the problem, centred.
    (:round)
    private function drawRoundHeader(dc as Graphics.Dc, s as Dictionary?, us as String, them as String) as Void {
        var h = dc.getHeight();
        if (s != null) {
            drawCentered(dc, h * 16 / 100, Graphics.FONT_XTINY, setLine(s, us, them));
        }
        drawCentered(dc, h * 26 / 100, Graphics.FONT_XTINY, isFine() ? clock() : statusText());
    }

    //! Round screens: "SERVE #2" under the serving team's score (WON / LOST at the end).
    (:round)
    private function drawServeRound(dc as Graphics.Dc, s as Dictionary, us as String) as Void {
        var w = dc.getWidth();
        var y = dc.getHeight() * 71 / 100;
        var win = s["win"];
        if (win instanceof String) {
            setColor(dc, win.equals(us) ? Graphics.COLOR_GREEN : Graphics.COLOR_RED);
            drawCentered(dc, y, Graphics.FONT_SMALL, win.equals(us) ? Tr.t("WON") : Tr.t("LOST"));
            setColor(dc, Graphics.COLOR_WHITE);
            return;
        }
        var srv = s["srv"];
        var ours = srv instanceof String && srv.equals(us);
        var p = s["p"];
        var text = (p instanceof Number && p > 0) ? Tr.t("SERVE") + " #" + p.toString() : Tr.t("SERVE");
        var x = ours ? w * 27 / 100 : w * 73 / 100;
        if (_client.sideOutShown()) {
            // The serve just changed teams: black on a green box for a few seconds.
            var font = Graphics.FONT_XTINY;
            var tw = dc.getTextWidthInPixels(text, font);
            var th = dc.getFontHeight(font);
            var pad = th / 4;
            setColor(dc, Graphics.COLOR_GREEN);
            dc.fillRoundedRectangle(x - tw / 2 - pad, y - th / 2, tw + 2 * pad, th, pad);
            dc.setColor(Graphics.COLOR_BLACK, Graphics.COLOR_TRANSPARENT);
            drawAt(dc, x, y, font, text);
        } else {
            setColor(dc, Graphics.COLOR_GREEN);
            drawAt(dc, x, y, Graphics.FONT_XTINY, text);
        }
        setColor(dc, Graphics.COLOR_WHITE);
    }

    //! Top left: set number, sets won (us first), connection state.
    private function drawHeader(dc as Graphics.Dc, s as Dictionary?, us as String, them as String) as Void {
        var x = sx(dc, 60);  // centre of the area left of the circle
        if (s != null) {
            drawAt(dc, x, sy(dc, 18), Graphics.FONT_XTINY, setLine(s, us, them));
        }
        // Second line: the time of day when all is well, otherwise the problem
        // (moved left if it would touch the round window: longer in Russian).
        var text = isFine() ? clock() : statusText();
        var box = subscreen();
        if (box != null) {
            var half = dc.getTextWidthInPixels(text, Graphics.FONT_XTINY) / 2;
            var right = (box.x as Number) - 8;  // clear of the window's ring
            if (x + half > right) {
                x = right - half > half + 1 ? right - half : half + 1;
            }
        }
        drawAt(dc, x, sy(dc, 42), Graphics.FONT_XTINY, text);
    }

    private function setLine(s as Dictionary, us as String, them as String) as String {
        return Tr.t("SET") + " " + num(s, "set").toString() + "  " +
               num(s, "s" + us.toLower()).toString() + "-" + num(s, "s" + them.toLower()).toString();
    }

    private function isFine() as Boolean {
        var st = _client.status;
        return st == BoardClient.ONLINE || (st == BoardClient.LOCAL && !_client.needBoard) ||
               (st == BoardClient.SYNCING && _client.pending() == 0);
    }

    //! The scoreboard's default team colours (display_ui kDefaultTeamColor):
    //! team A blue, team B red. The watch protocol carries no colours.
    const TEAM_A_COLOR = 0x00A0FF;
    const TEAM_B_COLOR = 0xFF2020;

    //! Big scores, the wearer's team on the left, each in its team's colour
    //! on colour screens (as on the board), white on black/white ones.
    private function drawScores(dc as Graphics.Dc, s as Dictionary, us as String, them as String,
                                round as Boolean) as Void {
        var w = dc.getWidth();
        var left = round ? w * 27 / 100 : w / 4 + 2;
        var right = round ? w * 73 / 100 : w * 3 / 4 - 2;
        var y = round ? dc.getHeight() * 52 / 100 : sy(dc, 102);  // below the circle (it ends at y 63 of 176)
        setColor(dc, teamColor(us));
        drawAt(dc, left, y, Graphics.FONT_NUMBER_THAI_HOT, num(s, us.toLower()).toString());
        setColor(dc, Graphics.COLOR_WHITE);
        drawAt(dc, w / 2, y, Graphics.FONT_MEDIUM, ":");
        setColor(dc, teamColor(them));
        drawAt(dc, right, y, Graphics.FONT_NUMBER_THAI_HOT, num(s, them.toLower()).toString());
        setColor(dc, Graphics.COLOR_WHITE);
    }

    private function teamColor(team as String) as Graphics.ColorType {
        return team.equals("A") ? TEAM_A_COLOR : TEAM_B_COLOR;
    }

    //! Bottom line: the most important thing right now.
    private function drawStatus(dc as Graphics.Dc, s as Dictionary, us as String, round as Boolean) as Void {
        var w = dc.getWidth();
        var h = dc.getHeight();
        var lineY = round ? h * 79 / 100 : sy(dc, 145);
        var margin = round ? w * 20 / 100 : sx(dc, 24);
        dc.drawLine(margin, lineY, w - margin, lineY);
        var text = "";
        var alert = true;  // yellow on colour screens, unless it is just HR / time
        var err = _client.error;
        var tl = _client.timeoutLeft();
        var bt = _client.breakLeft();
        if (err != null) {
            text = err;
        } else if (tl != null) {
            text = Tr.t("TIMEOUT") + " " + tl.toString();
        } else if (bt != null) {
            text = Tr.t("BREAK") + " " + duration(bt);
        } else if (s["tq"] == true && s["tg"] instanceof String) {
            text = "START: " + Tr.t("G") + (s["tg"] as String);  // tournament: the next game waits ("G7/15")
        } else if (s["win"] instanceof String) {
            text = "START: " + Tr.t("NEW");  // a new match (fits the round screens)
        } else if (s["mp"] instanceof String) {
            text = point(dc, Tr.t("MATCH PT"), who(s["mp"] as String, us), w - 2 * margin);
        } else if (s["sp"] instanceof String) {
            text = point(dc, Tr.t("SET PT"), who(s["sp"] as String, us), w - 2 * margin);
        } else if (s["sw"] == true) {
            text = Tr.t("SWITCH SIDES");
        } else {
            // Nothing urgent: heart rate (while recording) and the match time.
            // Up to two parts, two spaces apart (no array built every second).
            var n = 0;
            if (_recorder.isActive()) {
                var hr = _recorder.isRecording() ? heartRate() : Tr.t("PAUSED");
                if (hr.length() > 0) {
                    text = hr;
                    n = 1;
                }
            }
            var el = _client.elapsed();
            if (el != null) {
                text = n == 0 ? duration(el) : text + "  " + duration(el);
                n++;
            }
            if (s["tg"] instanceof String && n < 2) {
                var game = Tr.t("G") + (s["tg"] as String);  // tournament game "G7/15"
                text = n == 0 ? game : text + "  " + game;
            }
            alert = false;
        }
        if (alert) {
            setColor(dc, err != null ? Graphics.COLOR_RED : Graphics.COLOR_YELLOW);
        }
        drawCentered(dc, round ? h * 87 / 100 : sy(dc, 159), Graphics.FONT_XTINY, text);
        setColor(dc, Graphics.COLOR_WHITE);
    }

    // ---- Helpers ------------------------------------------------------------------

    //! Room for a word inside the round window (Russian words are longer).
    private function circleWidth(box as Graphics.BoundingBox?) as Number {
        return box != null ? (box.width as Number) - 4 : 60;
    }

    //! `font`, or the smallest font if the text does not fit `width`.
    private function fit(dc as Graphics.Dc, text as String, font as Graphics.FontType, width as Number) as Graphics.FontType {
        return dc.getTextWidthInPixels(text, font) <= width ? font : Graphics.FONT_XTINY;
    }

    //! The round window of Instinct models; null elsewhere (fenix has no
    //! getSubscreen at all).
    private function subscreen() as Graphics.BoundingBox? {
        return (WatchUi has :getSubscreen) ? WatchUi.getSubscreen() : null;
    }

    //! Positions of the Instinct layout, designed on 176x176, for this screen.
    private function sx(dc as Graphics.Dc, v as Number) as Number {
        return v * dc.getWidth() / 176;
    }

    private function sy(dc as Graphics.Dc, v as Number) as Number {
        return v * dc.getHeight() / 176;
    }

    //! Colour on colour screens; white on the black/white ones.
    private function setColor(dc as Graphics.Dc, color as Graphics.ColorType) as Void {
        dc.setColor(dc.getWidth() > 176 ? color : Graphics.COLOR_WHITE, Graphics.COLOR_TRANSPARENT);
    }

    private function statusText() as String {
        var n = _client.pending();
        switch (_client.status) {
            case BoardClient.NO_URL: return Tr.t("NO URL");
            case BoardClient.TOKEN: return Tr.t("BAD TOKEN");
            case BoardClient.NOT_PAIRED: return Tr.t("NOT PAIRED");
            case BoardClient.LOCAL: return _client.needBoard ? Tr.t("FIND BOARD") : Tr.t("LOCAL");
            case BoardClient.OFFLINE:
                if (_client.isBle()) {
                    return n > 0 ? Tr.t("BT LOST") + " +" + n.toString() : Tr.t("SEARCHING");
                }
                return n > 0 ? Tr.t("OFFLINE") + " +" + n.toString() : Tr.t("OFFLINE");
            case BoardClient.SYNCING: return n > 0 ? Tr.t("SENDING") + " " + n.toString() : Tr.t("SYNC");
            default: return Tr.t("ONLINE");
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
        return hr != null ? Tr.t("HR") + " " + hr.toString() : "";
    }

    //! "SET PT US", or just "SET PT" if a translation is too long for the
    //! line (the leading team is the one with the set point).
    private function point(dc as Graphics.Dc, label as String, team as String, width as Number) as String {
        var text = label + " " + team;
        return dc.getTextWidthInPixels(text, Graphics.FONT_XTINY) <= width ? text : label;
    }

    private function who(teams as String, us as String) as String {
        if (teams.length() > 1) {
            return Tr.t("BOTH");
        }
        return teams.equals(us) ? Tr.t("US") : Tr.t("THEM");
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
