// SPDX-License-Identifier: MIT
//
// Watch texts in the watch's own language. Connect IQ picks the resource
// folder by the watch's system language (resources-deu, -fre, -spa, -ita,
// -por, -gre, -rus, -ukr): the code has the English text, Tr.t("SET"),
// and each language folder's strings/tr.xml the translations as "|SET=..."
// lines in four string resources Tr1..Tr4. resources/strings/tr.xml
// (English and every language without a folder) has them empty, so the
// English text shows.
//
// Memory (the Instinct 2 has about 19 KB to spare): another language costs
// no memory, only a few KB of the download. Translations are looked up when
// first shown (one part loaded at a time) and kept in a small cache. A table
// of all of them, or a resource id per text, does not fit.
//
// The phone app's setting titles and the activity's data labels in Garmin
// Connect come from the same folders (strings/strings.xml).
//
// Button names (START, BACK) stay in English: they are printed on the watch.
// The board's team and player names stay as the board sends them (ASCII).

import Toybox.Lang;
import Toybox.WatchUi;

module Tr {
    const CACHE_MAX = 24;  // texts kept; a screen or menu shows fewer

    var _on as Boolean = false;  // the watch's language has translations
    var _cache as Dictionary<String, String> = {};

    //! At start: English (empty Tr1) or a translated language.
    function load() as Void {
        _on = (WatchUi.loadResource(Rez.Strings.Tr1) as String).length() > 8;
        _cache = {};
    }

    //! `en` in the watch's language (`en` itself if there is no translation).
    function t(en as String) as String {
        if (!_on) {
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

    //! The translation of `en` from tr.xml, or `en`.
    function find(en as String) as String {
        var key = "|" + en + "=";
        var parts = [Rez.Strings.Tr1, Rez.Strings.Tr2, Rez.Strings.Tr3, Rez.Strings.Tr4];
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

    //! A text with a number: f("{} points", 21) is "21 points" (word
    //! order and endings differ by language, so the number goes into the text).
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
}
