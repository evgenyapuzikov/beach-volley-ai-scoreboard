// SPDX-License-Identifier: MIT
//
// "Into the sea" (main menu): a screen for a swim between or after games.
//
// Instinct style (round window at the top right), designed on 176x176:
//
//   SEA            (  HR  )     window: heart rate ("--" without a reading:
//   IN 6:32        ( 112  )     the wrist sensor drops out under water)
//        23.4 °C  v             watch temperature to 0.1, arrow: falling / steady / rising
//         SETTLING              STABLE once it changes by 0.1 or less in 3 minutes
//    ‾‾‾\_______                the last 30 minutes, a sample every 20 s
//   ---------------------
//         14:05                 or the call back: YOUR GAME / NEXT GAME / GAME ON / BREAK OVER
//
// Colour screens: SEA and the time of day, the same temperature, state and
// curve, then "IN 6:32  HR 112" or the call back at the bottom.
//
// The watch measures itself, not the water: it settles in about 5-15
// minutes in the sea and stays a little warmer (the wrist), hence the arrow
// and SETTLING / STABLE. While this screen is open the activity records the
// swim as a lap of its own (Recorder.seaStart) and the board's call back
// buzzes (BoardClient.seaCallFor). BACK returns to the score; every other
// button and the touchscreen do nothing, so a wave scores no point.

import Toybox.Activity;
import Toybox.Graphics;
import Toybox.Lang;
import Toybox.Math;
import Toybox.Sensor;
import Toybox.SensorHistory;
import Toybox.System;
import Toybox.Time;
import Toybox.WatchUi;

class SeaView extends WatchUi.View {
    private var _client as BoardClient;
    private var _startS as Number;
    private var _samples as Array<Number> = [] as Array<Number>;  // tenths of a degree Celsius, every 20 s
    private var _nextS as Number = 0;
    private var _idle as String = "";  // the bottom line without a call back (frame)

    function initialize(client as BoardClient) {
        View.initialize();
        _client = client;
        _startS = Time.now().value();
    }

    function onUpdate(dc as Graphics.Dc) as Void {
        var now = Time.now().value();
        var c = Sensor.getInfo().temperature;
        if (c == null && (Toybox has :SensorHistory) && (SensorHistory has :getTemperatureHistory)) {
            // Some watches fill Sensor.Info only with an external sensor: the history has the
            // built-in one. vivoactive 5 / 6 have neither: no temperature ("--.-").
            var it = SensorHistory.getTemperatureHistory({:period => 1});
            var s = it != null ? it.next() : null;
            c = s != null ? s.data : null;
        }
        var t = c != null ? Math.round(c * 10).toNumber() : null;
        var n = _samples.size();
        if (t != null && (now >= _nextS || now < _nextS - 20)) {  // (or the clock stepped back)
            _nextS = now + 20;
            _samples.add(t);
            n++;
            if (n > 90) {  // 30 minutes
                _samples = _samples.slice(1, null) as Array<Number>;
                n--;
            }
        }
        // Change over the last 3 minutes in tenths (99 before that): the history
        // updates only every minute or two, so a shorter span can see no change
        // while the watch is still cooling.
        var d = n >= 10 ? _samples[n - 1] - _samples[n - 10] : 99;
        dc.setColor(Graphics.COLOR_WHITE, Graphics.COLOR_BLACK);
        dc.clear();
        var xt = Graphics.FONT_XTINY;
        var w = dc.getWidth();
        var info = Activity.getActivityInfo();
        var hr = info != null && info.currentHeartRate != null ? (info.currentHeartRate as Number).toString() : "--";
        // [temperature y, curve top, curve bottom, curve left, line y, line margin, bottom text y]
        var p = frame(dc, Tr.t("IN") + " " + duration(now - _startS), hr);
        var y = p[0];

        // "23.4" big, "°C" / "°F" beside it, a triangle under the unit while it changes.
        var f = System.getDeviceSettings().temperatureUnits == System.UNIT_STATUTE;
        var text = t != null ? (f ? t * 0.18 + 32 : t / 10.0).format("%.1f") : "--.-";
        var font = Graphics.FONT_NUMBER_MEDIUM;
        var unit = f ? "°F" : "°C";
        var uw = dc.getTextWidthInPixels(unit, xt);
        var x = w / 2 - uw / 2;
        drawAt(dc, x, y, font, text);
        x += dc.getTextWidthInPixels(text, font) / 2 + 2;
        var fh = dc.getFontHeight(font);
        dc.drawText(x, y - fh / 4, xt, unit, Graphics.TEXT_JUSTIFY_LEFT | Graphics.TEXT_JUSTIFY_VCENTER);
        if (d != 99 && d.abs() >= 2) {
            x += uw / 2;
            var ay = y + fh / 5;
            var a = sx(dc, 5);
            var k = d < 0 ? a : -a;
            dc.fillPolygon([[x - a, ay - k], [x + a, ay - k], [x, ay + k]]);
        }
        if (n > 0) {
            var stable = d.abs() <= 1;
            setColor(dc, stable ? Graphics.COLOR_GREEN : Graphics.COLOR_YELLOW);
            drawCentered(dc, p[1] - sy(dc, 10), xt, stable ? Tr.t("STABLE") : Tr.t("SETTLING"));
        }

        // The curve, the full width being 30 minutes; at least 1 degree high,
        // so sensor noise does not look like a change.
        if (n >= 2) {
            var lo = _samples[0];
            var hi = lo;
            for (var i = 1; i < n; i++) {
                lo = _samples[i] < lo ? _samples[i] : lo;
                hi = _samples[i] > hi ? _samples[i] : hi;
            }
            if (hi - lo < 10) {
                lo = (hi + lo) / 2 - 5;
                hi = lo + 10;
            }
            setColor(dc, 0x00A0FF);
            dc.setPenWidth(w > 176 ? 2 : 1);
            var left = p[3];
            var top = p[1];
            var h = p[2] - top;
            var px = left;
            var py = p[2] - h * (_samples[0] - lo) / (hi - lo);
            for (var i = 1; i < n; i++) {
                x = left + (w - 2 * left) * i / 89;
                y = p[2] - h * (_samples[i] - lo) / (hi - lo);
                dc.drawLine(px, py, x, y);
                px = x;
                py = y;
            }
            dc.setPenWidth(1);
        }
        setColor(dc, Graphics.COLOR_WHITE);
        dc.drawLine(p[5], p[4], w - p[5], p[4]);
        var call = _client.seaCall;
        if (call != null) {
            // Black on white (yellow on colour screens): the one thing to see from the water.
            var tw = dc.getTextWidthInPixels(call, xt);
            var th = dc.getFontHeight(xt);
            setColor(dc, Graphics.COLOR_YELLOW);
            dc.fillRoundedRectangle(w / 2 - tw / 2 - th / 3, p[6] - th / 2, tw + th * 2 / 3, th, th / 4);
            dc.setColor(Graphics.COLOR_BLACK, Graphics.COLOR_TRANSPARENT);
        }
        drawCentered(dc, p[6], xt, call != null ? call : _idle);
    }

    //! Instinct: SEA and the time in the sea left of the round window, heart
    //! rate in it; the time of day at the bottom.
    (:subscreen)
    private function frame(dc as Graphics.Dc, inSea as String, hr as String) as Array<Number> {
        var box = subscreen() as Graphics.BoundingBox;
        var x = sx(dc, 60);
        drawAt(dc, x, sy(dc, 18), Graphics.FONT_XTINY, Tr.t("SEA"));
        drawAt(dc, x, sy(dc, 42), Graphics.FONT_XTINY, inSea);
        x = (box.x as Number) + (box.width as Number) / 2;
        var y = (box.y as Number) + (box.height as Number) / 2;
        drawAt(dc, x, y - sy(dc, 12), Graphics.FONT_XTINY, Tr.t("HR"));
        drawAt(dc, x, y + sy(dc, 8), Graphics.FONT_SMALL, hr);
        _idle = clock();
        return [sy(dc, 80), sy(dc, 120), sy(dc, 139), sx(dc, 24), sy(dc, 145), sx(dc, 24), sy(dc, 159)];
    }

    //! Round and rectangular screens: SEA and the time of day on top; the
    //! time in the sea and heart rate at the bottom.
    (:round)
    private function frame(dc as Graphics.Dc, inSea as String, hr as String) as Array<Number> {
        var w = dc.getWidth();
        var h = dc.getHeight();
        drawCentered(dc, h * 14 / 100, Graphics.FONT_XTINY, Tr.t("SEA") + "  " + clock());
        _idle = inSea + "   " + Tr.t("HR") + " " + hr;
        return [h * 38 / 100, h * 60 / 100, h * 73 / 100, w * 22 / 100, h * 79 / 100, w * 20 / 100, h * 87 / 100];
    }
}

//! BACK returns to the score (and closes the swim's lap); every other key
//! and the touchscreen do nothing while swimming.
class SeaDelegate extends WatchUi.InputDelegate {
    private var _client as BoardClient;
    private var _recorder as Recorder;

    function initialize(client as BoardClient, recorder as Recorder) {
        InputDelegate.initialize();
        _client = client;
        _recorder = recorder;
    }

    function onKey(e as WatchUi.KeyEvent) as Boolean {
        if (e.getKey() == WatchUi.KEY_ESC) {
            _client.seaEnd();
            _recorder.seaEnd();
            WatchUi.popView(WatchUi.SLIDE_DOWN);
        }
        return true;
    }

    (:touch)
    function onTap(e as WatchUi.ClickEvent) as Boolean {
        return true;
    }

    (:touch)
    function onSwipe(e as WatchUi.SwipeEvent) as Boolean {
        return true;
    }
}
