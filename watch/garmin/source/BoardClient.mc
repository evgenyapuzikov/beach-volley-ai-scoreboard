// SPDX-License-Identifier: MIT
//
// Talks to the scoreboard over the watch protocol (docs/watch_protocol.md):
// intents go out one at a time with an increasing seq (stored on the watch,
// so the board never applies a retry twice), and every reply carries the
// board's state, which is all the watch shows. The watch never computes the
// score itself.

import Toybox.Application;
import Toybox.Attention;
import Toybox.Communications;
import Toybox.Lang;
import Toybox.System;
import Toybox.Time;
import Toybox.Timer;
import Toybox.WatchUi;

class BoardClient {
    // Connection state shown on the watch.
    enum {
        NO_URL,    // no board URL in the settings
        SYNCING,   // request in flight
        ONLINE,    // last request answered
        OFFLINE,   // no answer: retrying
        TOKEN,     // 401: wrong or missing token
    }

    const PROTOCOL = 1;
    const SYNC_EVERY_S = 5;     // poll for points scored elsewhere (voice, board)
    const RETRY_EVERY_S = 3;
    const MAX_QUEUE = 20;
    const ERROR_SHOW_S = 4;

    var state as Dictionary? = null;   // the board's compact state ("s")
    var status as Number = NO_URL;
    var error as String? = null;       // last failed action, shown briefly
    var errorUntil as Number = 0;
    var stateAtS as Number = 0;        // when "state" arrived (counts the timeout down)

    private var _queue as Array<Dictionary> = [] as Array<Dictionary>;
    private var _inFlight as Dictionary? = null;
    private var _seq as Number = 0;
    private var _id as String = "watch";
    private var _url as String = "";
    private var _token as String = "";
    private var _timer as Timer.Timer = new Timer.Timer();
    private var _nextSyncS as Number = 0;
    private var _nextRetryS as Number = 0;

    function initialize() {
        var seq = Application.Storage.getValue("seq");
        _seq = seq instanceof Number ? seq : 0;
        var saved = Application.Storage.getValue("state");
        if (saved instanceof Dictionary) {
            state = saved;
        }
        _id = watchId();
        loadSettings();
        var savedFor = Application.Storage.getValue("stateUrl");
        if (!(savedFor instanceof String) || !savedFor.equals(_url)) {
            state = null;  // saved for another board (or before this setting)
        }
    }

    function start() as Void {
        _timer.start(method(:onTick), 1000, true);
        sync();
    }

    function stop() as Void {
        _timer.stop();
        Application.Storage.setValue("seq", _seq);
        if (state != null) {
            Application.Storage.setValue("state", state as Dictionary<Application.Storage.KeyType, Application.Storage.ValueType>);
            Application.Storage.setValue("stateUrl", _url);
        }
    }

    function loadSettings() as Void {
        var url = Application.Properties.getValue("ServerUrl");
        var token = Application.Properties.getValue("Token");
        var newUrl = url instanceof String ? url : "";
        if (newUrl.length() == 0 || (!newUrl.equals(_url) && _url.length() > 0)) {
            state = null;  // no board, or another one: the old state means nothing here
            Application.Storage.deleteValue("state");
        }
        _url = newUrl;
        _token = token instanceof String ? token : "";
        if (_url.length() == 0) {
            status = NO_URL;
        } else if (status == NO_URL || status == TOKEN) {
            status = OFFLINE;
        }
    }

    //! "A" or "B": the team the wearer plays for.
    function myTeam() as String {
        var t = Application.Properties.getValue("MyTeam");
        return (t instanceof Number && t == 1) ? "B" : "A";
    }

    function setMyTeam(team as String) as Void {
        Application.Properties.setValue("MyTeam", team.equals("B") ? 1 : 0);
        WatchUi.requestUpdate();
    }

    function pending() as Number {
        return _queue.size() + (isAction(_inFlight) ? 1 : 0);
    }

    // ---- Intents ---------------------------------------------------------------

    function point(team as String) as Void { act("point", team); }
    function undo() as Void { act("undo", null); }
    function timeout(team as String) as Void { act("timeout", team); }
    function endTimeout() as Void { act("end_timeout", null); }
    function newMatch() as Void { act("new_match", null); }

    function sync() as Void {
        if (_inFlight == null && _queue.size() == 0) {
            send({"v" => PROTOCOL, "id" => _id, "do" => "sync"});
        }
    }

    private function act(what as String, team as String?) as Void {
        if (_queue.size() >= MAX_QUEUE) {
            showError("TOO MANY QUEUED");
            return;
        }
        _seq += 1;
        Application.Storage.setValue("seq", _seq);
        var msg = {"v" => PROTOCOL, "id" => _id, "seq" => _seq, "do" => what};
        if (team != null) {
            msg["team"] = team;
        }
        _queue.add(msg);
        pump();
        WatchUi.requestUpdate();
    }

    private function pump() as Void {
        if (_inFlight == null && _queue.size() > 0) {
            send(_queue[0]);
        }
    }

    private function send(msg as Dictionary) as Void {
        if (_url.length() == 0) {
            status = NO_URL;
            return;
        }
        _inFlight = msg;
        status = SYNCING;
        var headers = {"Content-Type" => Communications.REQUEST_CONTENT_TYPE_JSON};
        if (_token.length() > 0) {
            headers["X-BeachRef-Token"] = _token;
        }
        Communications.makeWebRequest(_url, msg as Dictionary<Object, Object>, {
            :method => Communications.HTTP_REQUEST_METHOD_POST,
            :headers => headers,
            :responseType => Communications.HTTP_RESPONSE_CONTENT_TYPE_JSON
        }, method(:onReceive));
    }

    function onReceive(code as Number, data as Dictionary or String or Null) as Void {
        var msg = _inFlight;
        _inFlight = null;
        var now = nowS();
        if (code == 200 && data instanceof Dictionary && data["s"] instanceof Dictionary) {
            state = data["s"] as Dictionary;
            stateAtS = now;
            status = ONLINE;
            _nextSyncS = now + SYNC_EVERY_S;
            if (isAction(msg)) {
                _queue.remove(msg);
                if (data["ok"] == true) {
                    if (data["dup"] != true) {
                        confirm();
                    }
                } else {
                    var e = data["error"];
                    showError(shortError(e instanceof String ? e : "failed"));
                }
            }
        } else if (code == 401) {
            if (status != TOKEN) {
                errorTone();
            }
            status = TOKEN;          // wait for new settings
        } else if (code >= 400 && code < 500 && isAction(msg)) {
            _queue.remove(msg);      // the board will never accept it: drop
            showError("REJECTED " + code);
            status = ONLINE;
        } else {
            if (status != OFFLINE) {
                errorTone();         // once when the board goes away, not on every retry
            }
            status = OFFLINE;        // network error or 5xx: retry the same seq
            _nextRetryS = now + RETRY_EVERY_S;
        }
        pump();
        WatchUi.requestUpdate();
    }

    // ---- Timer: countdown redraw, polling, retries --------------------------------

    function onTick() as Void {
        var now = nowS();
        if (_inFlight == null) {
            if (status == OFFLINE && now >= _nextRetryS) {
                if (_queue.size() > 0) {
                    pump();
                } else {
                    sync();
                }
            } else if (status == ONLINE && now >= _nextSyncS) {
                sync();
            }
        }
        if (error != null && now >= errorUntil) {
            error = null;
        }
        WatchUi.requestUpdate();  // countdown and status line
    }

    // ---- Helpers -----------------------------------------------------------------

    //! An intent (point, undo, ...), not a sync. Strings are compared with
    //! equals(): == / != compare object references in Monkey C.
    private function isAction(msg as Dictionary?) as Boolean {
        if (msg == null) {
            return false;
        }
        var what = msg["do"];
        return what instanceof String && !what.equals("sync");
    }

    private function confirm() as Void {
        if (setting("Vibrate", false) && (Attention has :vibrate)) {
            Attention.vibrate([new Attention.VibeProfile(60, 120)]);
        }
    }

    private function errorTone() as Void {
        if (setting("ErrorSound", true) && (Attention has :playTone)) {
            Attention.playTone(Attention.TONE_ERROR);
        }
    }

    private function setting(key as String, fallback as Boolean) as Boolean {
        var v = Application.Properties.getValue(key);
        return v instanceof Boolean ? v : fallback;
    }

    //! Seconds left of the board's timeout countdown, counted down locally
    //! between syncs; null when none runs.
    function timeoutLeft() as Number? {
        var tl = state != null ? state["tl"] : null;
        if (!(tl instanceof Number)) {
            return null;
        }
        var left = tl - (nowS() - stateAtS);
        return left > 0 ? left : null;  // ran out: the board's TIME / whistle
    }

    //! One status line (about 14 characters at this font size).
    private function shortError(e as String) as String {
        if (e.find("no timeouts") != null) {
            return "NO TIMEOUTS";
        } else if (e.equals("match_over")) {
            return "MATCH IS OVER";
        } else if (e.equals("nothing_to_undo")) {
            return "NOTHING TO UNDO";
        }
        return e.length() > 16 ? e.substring(0, 16) as String : e;
    }

    private function showError(text as String) as Void {
        errorTone();
        error = text.toUpper();
        errorUntil = nowS() + ERROR_SHOW_S;
    }

    private function nowS() as Number {
        return Time.now().value();
    }

    //! A stable id for this watch (the board keeps one seq per id).
    private function watchId() as String {
        var saved = Application.Storage.getValue("id");
        if (saved instanceof String) {
            return saved;
        }
        var uid = System.getDeviceSettings().uniqueIdentifier;
        var id = uid != null ? "w" + uid.substring(0, 16) : "w" + Time.now().value().toString();
        Application.Storage.setValue("id", id);
        return id;
    }
}
