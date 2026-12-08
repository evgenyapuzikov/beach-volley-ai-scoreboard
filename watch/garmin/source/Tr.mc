// SPDX-License-Identifier: MIT
//
// Watch texts in English or Russian. The "Language" setting (phone app and
// Setup -> Language): 0 = Auto (the watch's own language), 1 = English,
// 2 = Russian. Connect IQ picks resource folders (resources-rus) by the
// watch language only, so an app setting needs its own texts: the code has
// the English text, Tr.t("SET"), and resources/strings/ru.xml the Russian
// ones as "|SET=СЕТ" lines in four string resources.
//
// Memory (the Instinct 2 has about 19 KB to spare): English costs nothing
// beyond the code. Russian texts are looked up when first shown (one part
// loaded at a time) and kept in a small cache. A table of all of them, or a
// resource id per text, does not fit.
//
// The phone app's setting titles and the activity's data labels in Garmin
// Connect follow the phone / watch language (resources-rus), as Connect IQ
// does for every app.
//
// Button names (START, BACK) stay in English: they are printed on the watch.
// The board's team and player names stay as the board sends them (ASCII).

import Toybox.Application;
import Toybox.Lang;
import Toybox.System;
import Toybox.WatchUi;

module Tr {
    const AUTO = 0;
    const ENGLISH = 1;
    const RUSSIAN = 2;
    const CACHE_MAX = 24;  // texts kept; a screen or menu shows fewer

    var _russian as Boolean = false;
    var _cache as Dictionary<String, String> = {};

    //! The "Language" setting, 0..2.
    function setting() as Number {
        var v = Application.Properties.getValue("Language");
        return v instanceof Number && v >= AUTO && v <= RUSSIAN ? v as Number : AUTO;
    }

    function setSetting(v as Number) as Void {
        Application.Properties.setValue("Language", v);
        load();
    }

    //! At start and when the setting changes.
    function load() as Void {
        var v = setting();
        _russian = v == RUSSIAN || (v == AUTO && System.getDeviceSettings().systemLanguage == System.LANGUAGE_RUS);
        _cache = {};
    }

    function russian() as Boolean {
        return _russian;
    }

    //! `en` in the chosen language (`en` itself if there is no translation).
    function t(en as String) as String {
        if (!_russian) {
            return en;
        }
        var v = _cache[en];
        if (v == null) {
            v = find(en);
            if (_cache.size() >= CACHE_MAX) {
                _cache = {};
            }
            _cache[en] = v;
        }
        return v;
    }

    //! The Russian text of `en` from ru.xml, or `en`.
    function find(en as String) as String {
        var key = "|" + en + "=";
        var parts = [Rez.Strings.Ru1, Rez.Strings.Ru2, Rez.Strings.Ru3, Rez.Strings.Ru4];
        for (var i = 0; i < parts.size(); i++) {
            var all = WatchUi.loadResource(parts[i]) as String;
            var at = all.find(key);
            if (at != null) {
                var rest = all.substring(at + key.length(), all.length()) as String;
                var end = rest.find("|");
                return trimEnd(end != null ? rest.substring(0, end) as String : rest);
            }
        }
        return en;
    }

    //! Without the line break and indent before the next "|".
    function trimEnd(s as String) as String {
        var chars = s.toCharArray();
        var n = chars.size();
        while (n > 0 && (chars[n - 1] == ' ' || chars[n - 1] == '\n' || chars[n - 1] == '\r' || chars[n - 1] == '\t')) {
            n--;
        }
        return s.substring(0, n) as String;
    }

    //! A text with a number: f("{} points", 21) is "21 points" (Russian
    //! word order and endings differ, so the number goes into the text).
    function f(en as String, n as Number) as String {
        var text = t(en);
        var i = text.find("{}");
        if (i == null) {
            return text;
        }
        return text.substring(0, i) + n.toString() + text.substring(i + 2, text.length());
    }

    //! An error text from the board (BleFrames.errorText) or LocalBoard, for
    //! the status line; null if it has no translation (shown as it is).
    function error(e as String) as String? {
        if (e.find("no timeouts") != null) {
            return t("NO TIMEOUTS");
        } else if (e.equals("match_over")) {
            return t("MATCH IS OVER");
        } else if (e.equals("nothing_to_undo")) {
            return t("NOTHING TO UNDO");
        }
        var tr = t(e);
        return tr.equals(e) ? null : tr;
    }

    //! Setup's "Language" sublabel: each language in its own name.
    function label(v as Number) as String {
        return v == ENGLISH ? "English" : (v == RUSSIAN ? "Русский" : t("Auto"));
    }
}
