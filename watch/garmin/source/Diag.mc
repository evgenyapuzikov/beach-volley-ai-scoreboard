// SPDX-License-Identifier: MIT
//
// Diagnostics: a log line per action and per problem, with the memory in use,
// and the numbers for the menu's "Diagnostics" screen.
//
// Log lines are written only with the "Debug log" setting on (off by
// default; phone app settings or the watch menu). System.println goes to the
// simulator console, and on a watch to GARMIN/APPS/LOGS/<APP>.TXT, but only
// when that file already exists (create it empty over USB; <APP> is the name
// of the app's .PRG in GARMIN/APPS). The watch does not rotate that file:
// delete it after copying it off. The Diagnostics screen works either way.
// Crashes are logged by the watch itself in GARMIN/APPS/LOGS/CIQ_LOG.YML.

import Toybox.Application;
import Toybox.Graphics;
import Toybox.Lang;
import Toybox.System;
import Toybox.Time;
import Toybox.Time.Gregorian;
import Toybox.WatchUi;

module Diag {
    const VERSION = "1.10.1";

    var peakBytes as Number = 0;
    var lastError as String = "";
    var enabled as Boolean = false;  // setting "Debug log" (off by default)

    //! Reads the "Debug log" setting (at start and when settings change).
    function load() as Void {
        var v = Application.Properties.getValue("DebugLog");
        enabled = v instanceof Boolean && v;
    }

    //! Menu toggle: also saved as the setting.
    function setEnabled(on as Boolean) as Void {
        Application.Properties.setValue("DebugLog", on);
        enabled = on;
        if (on) {
            log("debug log on " + VERSION);
        }
    }

    //! "14:05:09 52/92K point A ok" (only with "Debug log" on).
    function log(msg as String) as Void {
        var used = sample();
        if (!enabled) {
            return;
        }
        var t = Gregorian.info(Time.now(), Time.FORMAT_SHORT);
        System.println(t.hour.format("%02d") + ":" + t.min.format("%02d") + ":" + t.sec.format("%02d") + " " +
                       (used / 1024).toString() + "/" + (System.getSystemStats().totalMemory / 1024).toString() +
                       "K " + msg);
    }

    function error(msg as String) as Void {
        lastError = msg;
        log("ERROR " + msg);
    }

    //! Memory in use now; keeps the peak.
    function sample() as Number {
        var used = System.getSystemStats().usedMemory;
        if (used > peakBytes) {
            peakBytes = used;
        }
        return used;
    }

    function memoryText() as String {
        var st = System.getSystemStats();
        sample();
        return (st.usedMemory / 1024).toString() + "/" + (st.totalMemory / 1024).toString() + "K peak " +
               (peakBytes / 1024).toString() + "K";
    }
}

//! Menu "Diagnostics": version, mode, memory, undo steps, last error.
class DiagView extends WatchUi.View {
    private var _client as BoardClient;

    function initialize(client as BoardClient) {
        View.initialize();
        _client = client;
    }

    function onUpdate(dc as Graphics.Dc) as Void {
        dc.setColor(Graphics.COLOR_WHITE, Graphics.COLOR_BLACK);
        dc.clear();
        var lines = [
            "BeachRef " + Diag.VERSION,
            _client.isLocal() ? Tr.t("WATCH ONLY") : Tr.t("SCOREBOARD"),
            Tr.t("MEM") + " " + Diag.memoryText(),
            Tr.t("UNDO STEPS") + " " + _client.undoSteps().toString(),
            Diag.lastError.length() > 0 ? Diag.lastError : Tr.t("no errors")
        ];
        var h = dc.getHeight();
        var x = dc.getWidth() / 2;
        var c = Graphics.TEXT_JUSTIFY_CENTER | Graphics.TEXT_JUSTIFY_VCENTER;
        for (var i = 0; i < lines.size(); i++) {
            dc.drawText(x, h * (blockTop(76, 30) + i * 21) / 176, Graphics.FONT_XTINY, lines[i], c);
        }
    }
}
