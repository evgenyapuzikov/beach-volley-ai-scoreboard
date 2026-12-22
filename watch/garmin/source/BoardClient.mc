// SPDX-License-Identifier: MIT
//
// Talks to the scoreboard over the watch protocol (docs/watch_protocol.md):
// intents go out one at a time with an increasing seq (stored on the watch,
// so the board never applies a retry twice), and every reply carries the
// board's state, which is all the watch shows. With a board the watch never
// computes the score itself. Without a board URL it scores standalone
// (LocalBoard), producing the same state.
//
// Every new state goes through publish(): alerts for a side switch, a set
// won and the match end, and the activity recording's score fields.
//
// Transports (docs/watch_ble.md): Bluetooth straight to the board (BleLink,
// "Scoreboard (Bluetooth)"), or HTTPS through the phone ("Scoreboard (web)",
// the cloud demo). Both answer through onReceive with the same reply.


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
        SYNCING,   // request in flight
        ONLINE,    // last request answered
        OFFLINE,   // no answer: retrying
        TOKEN,     // 401: wrong or missing token
        LOCAL,     // no board URL: standalone scoring on the watch
        NOT_PAIRED,  // Bluetooth: the board does not know this watch (Find board)
    }

    // Menu "Mode".
    enum {
        MODE_BLE,    // Scoreboard (Bluetooth)
        MODE_WEB,    // Scoreboard (web)
        MODE_LOCAL,  // Watch only
    }

    const PROTOCOL = 1;
    const SYNC_DEFAULT_S = 20;  // poll for points scored elsewhere (voice, board)
    const SYNC_MIN_S = 5;
    const SYNC_MAX_S = 600;
    const RETRY_EVERY_S = 3;
    const MAX_QUEUE = 20;
    const ERROR_SHOW_S = 4;

    var state as Dictionary? = null;   // the board's compact state ("s")
    var status as Number = OFFLINE;  // set by loadSettings()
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
    private var _syncEveryS as Number = 20;  // 0 = no automatic sync
    private var _nextRetryS as Number = 0;
    private var _local as LocalBoard? = null;
    private var _ble as BleLink? = null;
    private var _bleCode as Number = -1;   // board the link was started for
    // Bluetooth starts on the first tick (~1 s), not during the app's launch:
    // like the activity and GPS (Recorder.startSoon), the watch's native
    // stacks are not started while it is still showing the launch screen.
    private var _launching as Boolean = true;
    private var _bleStartSoon as Boolean = false;
    private var _onFound as Method? = null;
    var needBoard as Boolean = false;      // Bluetooth chosen, no board yet: "FIND BOARD"
    private var _breakBuzzedAt as Number = 0;  // end time of the break already buzzed
    // "Into the sea" (Sea.mc): the call back to the court, buzzed up to 3 times.
    var seaCall as String? = null;
    private var _sea as Boolean = false;
    private var _seaBuzzLeft as Number = 0;
    private var _seaNextBuzzS as Number = 0;
    private var _recorder as Recorder?;

    function initialize(recorder as Recorder?) {
        _recorder = recorder;
        var seq = Application.Storage.getValue("seq");
        _seq = seq instanceof Number ? seq : nowS();
        var saved = Application.Storage.getValue("state");
        if (saved instanceof Dictionary) {
            // Saved when the app closed: its countdowns are long over.
            saved.remove("tl");
            saved.remove("bt");
            state = saved;
            stateAtS = nowS();
        }
        _id = watchId();
        loadSettings();
        var savedFor = Application.Storage.getValue("stateUrl");
        if (_local == null && (!(savedFor instanceof String) || !savedFor.equals(stateKey()))) {
            state = null;  // saved for another board (or before this setting); watch only has its own
        }
    }

    function start() as Void {
        _timer.start(method(:onTick), 1000, true);
        sync();
    }

    function isLocal() as Boolean {
        return _local != null;
    }

    //! Undo steps kept on the watch (watch only mode), for diagnostics.
    function undoSteps() as Number {
        return _local != null ? (_local as LocalBoard).eventCount() : 0;
    }

    function stop() as Void {
        _timer.stop();
        Application.Storage.setValue("seq", _seq);
        if (_local != null) {
            (_local as LocalBoard).save();
        } else if (state != null) {
            Application.Storage.setValue("state", state as Dictionary<Application.Storage.KeyType, Application.Storage.ValueType>);
            Application.Storage.setValue("stateUrl", stateKey());
        }
        if (_ble != null) {
            (_ble as BleLink).stop();  // frees the board's connection slot
        }
    }

    //! Which board the saved state belongs to.
    private function stateKey() as String {
        return _ble != null ? "ble:" + _bleCode.toString() : _url;
    }

    // ---- Mode and board choice (menu) ---------------------------------------------

    function mode() as Number {
        if (!setting("UseBoard", false)) {
            return MODE_LOCAL;
        }
        return setting("UseBle", false) ? MODE_BLE : MODE_WEB;
    }

    function setMode(m as Number) as Void {
        Application.Properties.setValue("UseBoard", m != MODE_LOCAL);
        if (m != MODE_LOCAL) {
            Application.Properties.setValue("UseBle", m == MODE_BLE);
        }
        loadSettings();
        sync();
        WatchUi.requestUpdate();
    }

    //! A board URL is set (Web mode without one scores on the watch).
    function hasUrl() as Boolean {
        return _url.length() > 0;
    }

    function isBle() as Boolean {
        return _ble != null;
    }

    function boardCode() as Number {
        return intSetting("BoardCode", -1);
    }

    //! Find board: scan, then onFound(found as Dictionary "BR-xxxx" -> pairing open).
    function findBoards(onFound as Method) as Void {
        if (_ble == null) {
            _ble = new BleLink(self);
        }
        _onFound = onFound;
        (_ble as BleLink).find(method(:onFindDone));
    }

    function onFindDone(found as Dictionary) as Void {
        var cb = _onFound;
        _onFound = null;
        _bleCode = -1;  // restart the link as the settings say
        loadSettings();
        if (cb != null) {
            cb.invoke(found);
        }
    }

    //! Use this board from now on; pair with it on the next connection.
    function chooseBoard(code as Number) as Void {
        if (code != boardCode()) {
            dropBoard();
        }
        Application.Properties.setValue("BoardCode", code);
        Application.Properties.setValue("UseBoard", true);
        Application.Properties.setValue("UseBle", true);
        _bleCode = -1;
        loadSettings();
        WatchUi.requestUpdate();
    }

    // ---- Bluetooth callbacks (BleLink) ----------------------------------------------

    function onBleReady(s as Dictionary) as Void {
        publish(s);
        status = ONLINE;
        _nextSyncS = nowS() + _syncEveryS;
        pump();
        WatchUi.requestUpdate();
    }

    //! A change made elsewhere (voice, the board, another watch).
    function onBlePush(s as Dictionary) as Void {
        publish(s);
        WatchUi.requestUpdate();
    }

    function onBleLost(hadPending as Boolean) as Void {
        if (hadPending) {
            _inFlight = null;  // retried with the same seq after reconnecting
        }
        if (status != OFFLINE) {
            Diag.error("ble: lost");
            errorTone();
        }
        status = OFFLINE;
        _nextRetryS = nowS() + RETRY_EVERY_S;
        WatchUi.requestUpdate();
    }

    function onBleCancelled() as Void {
        _inFlight = null;
    }

    function onBleProblem(text as String) as Void {
        _inFlight = null;
        status = NOT_PAIRED;
        // Unknown to the board and its pairing is closed: say what to do.
        showError(text.equals("pairing closed") ? Tr.t("say: pair watch") : shortError(text));
        WatchUi.requestUpdate();
    }

    //! Another board or transport: its state and queued actions mean nothing now.
    private function dropBoard() as Void {
        state = null;
        _queue = [] as Array<Dictionary>;
        _inFlight = null;
    }

    function loadSettings() as Void {
        if (_onFound != null) {
            return;  // the search goes on (SEARCHING waits for it); onFindDone loads them
        }
        var url = Application.Properties.getValue("ServerUrl");
        var token = Application.Properties.getValue("Token");
        var newUrl = url instanceof String ? url : "";
        var useBoard = setting("UseBoard", false);
        var useBle = useBoard && setting("UseBle", false) && BleLink.supported();
        var code = intSetting("BoardCode", -1);
        // Web mode: no URL, or another one: the old state means nothing here.
        // Bluetooth has no URL; its state stays (another board: below).
        if (!(useBle && code >= 0) && (newUrl.length() == 0 || (!newUrl.equals(_url) && _url.length() > 0))) {
            dropBoard();
            Application.Storage.deleteValue("state");
        }
        _url = newUrl;
        _token = token instanceof String ? token : "";
        var every = Application.Properties.getValue("SyncSeconds");
        _syncEveryS = every instanceof Number ? every : SYNC_DEFAULT_S;
        if (_syncEveryS != 0) {
            _syncEveryS = _syncEveryS < SYNC_MIN_S ? SYNC_MIN_S : (_syncEveryS > SYNC_MAX_S ? SYNC_MAX_S : _syncEveryS);
        }
        _nextSyncS = nowS() + (_syncEveryS > 0 ? _syncEveryS : 0);
        needBoard = useBle && code < 0;
        if (useBle && code >= 0) {
            // Scoreboard (Bluetooth): straight to board "BR-<code>".
            if (_local != null) {
                (_local as LocalBoard).save();
                _local = null;
                state = null;  // the board's state replaces the local match (no alerts between the two)
            }
            if (_ble == null) {
                _ble = new BleLink(self);
                _queue = [] as Array<Dictionary>;
                _inFlight = null;
            }
            if (_bleCode != code) {
                if (_bleCode >= 0) {
                    dropBoard();  // another board
                }
                _bleCode = code;
                if (_launching) {
                    _bleStartSoon = true;  // onTick
                } else {
                    startBle();
                }
                status = OFFLINE;
            }
            return;
        }
        if (_ble != null) {
            (_ble as BleLink).stop();
            dropBoard();
            _ble = null;
            _bleCode = -1;
            _bleStartSoon = false;
        }
        if (_url.length() == 0 || !useBoard || needBoard) {
            // No board, or "Watch only" mode: standalone scoring with the
            // "Without board" settings; the board is never contacted.
            _inFlight = null;
            _queue = [] as Array<Dictionary>;  // nothing waits to be sent to the board later
            var pts = intSetting("LocalPoints", 21);
            var bestOf = intSetting("LocalBestOf", 1);
            var players = intSetting("LocalPlayers", 2);
            var switchEvery = intSetting("LocalSwitch", -1);
            var first = intSetting("LocalFirstServe", 0) == 1 ? other(myTeam()) : myTeam();
            if (_local == null) {
                _local = new LocalBoard(pts, bestOf, players, switchEvery, first);
            } else {
                (_local as LocalBoard).configure(pts, bestOf, players, switchEvery, first);
            }
            status = LOCAL;
            state = (_local as LocalBoard).snapshot();
            stateAtS = nowS();
        } else {
            if (_local != null) {
                (_local as LocalBoard).save();
                _local = null;
                state = null;  // the board's state replaces the local match (no alerts between the two)
            }
            if (status == TOKEN || status == LOCAL) {
                status = OFFLINE;
            }
        }
    }

    //! "A" or "B": the team the wearer plays for. In a tournament with
    //! "Tournament player #" set: that player's team in this game ("tp"
    //! "13|25"); if he sits out, the "My team" setting.
    function myTeam() as String {
        var p = Application.Properties.getValue("TourPlayer");
        var tp = state != null ? (state as Dictionary)["tp"] : null;
        if (p instanceof Number && p > 0 && tp instanceof String) {
            var bar = (tp as String).find("|");
            var at = (tp as String).find(p.toString());
            if (bar != null && at != null) {
                return at < bar ? "A" : "B";
            }
        }
        var t = Application.Properties.getValue("MyTeam");
        return (t instanceof Number && t == 1) ? "B" : "A";
    }

    //! Tournament: the board waits for "next game" ("tq").
    function tournamentWaiting() as Boolean {
        var tq = state != null ? (state as Dictionary)["tq"] : null;
        return tq instanceof Boolean ? tq as Boolean : false;
    }

    //! Tournament: START while the board waits starts the next game.
    function nextGame() as Void { act("next_game", null, null); }

    function setMyTeam(team as String) as Void {
        Application.Properties.setValue("MyTeam", team.equals("B") ? 1 : 0);
        if (_local != null) {
            loadSettings();  // "first serve: us / them" follows the team
        }
        WatchUi.requestUpdate();
    }

    //! Match time in seconds: the board's clock ("el"), counted on between syncs.
    function elapsed() as Number? {
        var s = state;
        if (s == null) {
            return null;
        }
        var el = (s as Dictionary)["el"];
        if (!(el instanceof Number)) {
            return null;
        }
        var over = (s as Dictionary)["win"] != null;
        return over ? el : el + (nowS() - stateAtS);
    }

    function pending() as Number {
        return _queue.size() + (isAction(_inFlight) ? 1 : 0);
    }

    // ---- Intents ---------------------------------------------------------------

    function point(team as String) as Void { act("point", team, null); }
    function undo() as Void { act("undo", null, null); }
    function timeout(team as String) as Void { act("timeout", team, null); }
    function endTimeout() as Void { act("end_timeout", null, null); }
    //! Break timer (e.g. between sets), 10 s .. 10 min.
    function startBreak(seconds as Number) as Void { act("timer", null, {"seconds" => seconds}); }
    function stopBreak() as Void { act("stop_timer", null, null); }
    function newMatch() as Void { act("new_match", null, null); }
    //! The match is won (START then offers a new one).
    function matchOver() as Boolean {
        var s = state;
        if (s == null) {
            return false;
        }
        return ((s as Dictionary)["win"] instanceof String) as Boolean;
    }
    //! Who serves first, at 0-0 or between sets (then the next set starts).
    //! The board takes it as "settings" with only the team (first_server_team).
    function setServer(team as String) as Void {
        if (_local != null) {
            act("serve", team, null);
        } else {
            act("settings", team, null);
        }
    }

    //! The set just ended (the match did not): who serves next? Asked from
    //! onTick while the score screen shows (never on top of a menu, and never
    //! from inside a redraw).
    var askServe as Boolean = false;
    var scoreShown as Boolean = false;  // ScoreView.onShow / onHide

    //! A point just passed the serve to the other team (a side-out): the
    //! screen shows the serve indicator inverted until then (nowS()).
    const SIDE_OUT_S = 4;
    private var _sideOutUntilS as Number = 0;

    function sideOutShown() as Boolean {
        return nowS() < _sideOutUntilS;
    }

    private function askServeIfShown() as Void {
        if (askServe && scoreShown) {
            askServe = false;
            WatchUi.pushView(firstServeMenu(Tr.t("Next set: serve")), new ChoiceDelegate(:firstServe, self, null, null), WatchUi.SLIDE_UP);
        }
    }

    // ---- Match settings (watch menu) ---------------------------------------------

    //! Property behind each setting in standalone mode.
    private function localKey(key as Symbol) as String {
        switch (key) {
            case :points: return "LocalPoints";
            case :sets: return "LocalBestOf";
            case :switch: return "LocalSwitch";
            default: return "LocalPlayers";
        }
    }

    //! Current value as MatchSettings shows it (null = unknown).
    function currentSetting(key as Symbol) as Number? {
        if (_local != null) {
            var fallback = 2;  // :players
            switch (key) {
                case :points: fallback = 21; break;
                case :sets: fallback = 1; break;
                case :switch: fallback = -1; break;
            }
            return intSetting(localKey(key), fallback);
        }
        var s = state;
        if (s == null) {
            return null;
        }
        var field = null;
        switch (key) {
            case :points: field = "to"; break;
            case :sets: field = "bo"; break;
            case :switch: field = "si"; break;
            default: field = "pp"; break;
        }
        var v = (s as Dictionary)[field];
        if (!(v instanceof Number)) {
            return null;
        }
        var at = (s as Dictionary)["sat"];
        if (key == :switch && at instanceof Number && at > 0) {
            return 100 + at;  // "At N" (MatchSettings)
        }
        return key == :players && v == 0 ? 1 : v;
    }

    //! Standalone: the watch's settings (at once before the first point,
    //! otherwise next match). With a board: the board's match ("settings").
    function changeSetting(key as Symbol, value as Number) as Void {
        if (_local != null) {
            Application.Properties.setValue(localKey(key), value);
            loadSettings();
            sync();
            return;
        }
        var extra = {};
        if (key == :points) {
            extra["win_points"] = value;
        } else if (key == :sets) {
            extra["best_of_sets"] = value;
        } else if (key == :switch) {
            if (value >= 100) {
                extra["side_switch_at"] = value - 100;  // "At 6": once per set, at that team score
            } else {
                // -1 = standard (7 in sets to 21+, else 5), 0 = never, N = every N.
                extra["side_switch_interval"] = value;
            }
        } else {
            extra["players_per_team"] = value <= 1 ? 0 : value;
        }
        act("settings", null, extra);
    }

    //! Starts (or restarts) the Bluetooth link to board _bleCode.
    private function startBle() as Void {
        (_ble as BleLink).start(_bleCode);
    }

    function sync() as Void {
        if (_local != null) {
            publish((_local as LocalBoard).snapshot());
            return;
        }
        if (_ble != null && status == NOT_PAIRED) {
            // The board refused this watch (not paired, pairing closed, too
            // many watches) and the link let go; START tries again, e.g.
            // after "pair watch" on the board.
            startBle();
            status = OFFLINE;
            WatchUi.requestUpdate();
            return;
        }
        if (_inFlight == null) {
            if (_queue.size() > 0) {
                send(_queue[0]);
            } else {
                send({"v" => PROTOCOL, "id" => _id, "do" => "sync"});
            }
        }
    }

    private function act(what as String, team as String?, extra as Dictionary?) as Void {
        if (_local != null) {
            var board = _local as LocalBoard;
            var r = what.equals("timer") ? board.startBreak((extra as Dictionary)["seconds"] as Number)
                                         : board.apply(what, team);
            board.save();
            publish(board.snapshot());
            if (r["ok"] == true) {
                if (Diag.enabled) {  // the text is built only when the log is on (every point)
                    Diag.log(what + (team != null ? " " + team : "") + " ok, steps " + board.eventCount().toString());
                }
                if (what.equals("point")) {
                    confirm();
                }
            } else {
                var e = r["error"];
                Diag.error(what + ": " + (e instanceof String ? e : "failed"));
                showError(shortError(e instanceof String ? e : "failed"));
            }
            WatchUi.requestUpdate();
            return;
        }
        if (_queue.size() >= MAX_QUEUE) {
            Diag.error("queue full, " + what + " dropped");
            showError(Tr.t("TOO MANY QUEUED"));
            return;
        }
        if (Diag.enabled) {
            Diag.log("send " + what + (team != null ? " " + team : "") + ", queued " + (_queue.size() + 1).toString());
        }
        _seq += 1;
        Application.Storage.setValue("seq", _seq);
        var msg = {"v" => PROTOCOL, "id" => _id, "seq" => _seq, "do" => what};
        if (team != null) {
            msg["team"] = team;
        }
        if (extra != null) {
            var keys = (extra as Dictionary).keys();
            for (var i = 0; i < keys.size(); i++) {
                msg[keys[i]] = (extra as Dictionary)[keys[i]];
            }
        }
        _queue.add(msg);
        if (status == ONLINE) {
            pump();
        }
        WatchUi.requestUpdate();
    }

    private function pump() as Void {
        if (_inFlight == null && _queue.size() > 0 && status != TOKEN && status != NOT_PAIRED) {
            send(_queue[0]);
        }
    }

    private function send(msg as Dictionary) as Void {
        if (_ble != null) {
            if (status == NOT_PAIRED) {
                return;  // kept in the queue; START reconnects (sync)
            }
            _inFlight = msg;
            status = SYNCING;
            if (!(_ble as BleLink).send(msg)) {
                // Not connected (yet): retried by onTick, or when the link is ready.
                _inFlight = null;
                status = OFFLINE;
                _nextRetryS = nowS() + RETRY_EVERY_S;
            }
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
            :responseType => Communications.HTTP_RESPONSE_CONTENT_TYPE_JSON,
            :context => msg
        }, method(:onWeb));
    }

    //! A late reply to a request given up meanwhile (mode or board changed) is ignored.
    function onWeb(code as Number, data as Dictionary or String or Null, sent as Object) as Void {
        if (_inFlight == sent) {
            onReceive(code, data);
        }
    }

    function onReceive(code as Number, data as Dictionary or String or Null) as Void {
        var msg = _inFlight;
        _inFlight = null;
        var now = nowS();
        if (code == 200 && data instanceof Dictionary && data["s"] instanceof Dictionary) {
            publish(data["s"] as Dictionary);
            status = ONLINE;
            _nextSyncS = now + _syncEveryS;
            if (isAction(msg)) {
                _queue.remove(msg as Dictionary);
                if (data["ok"] == true) {
                    if (data["dup"] != true) {
                        confirm();
                    }
                } else {
                    var e = data["error"];
                    Diag.error("board: " + (e instanceof String ? e : "failed"));
                    showError(shortError(e instanceof String ? e : "failed"));
                }
            }
        } else if (code == 401) {
            Diag.error("HTTP 401 (token)");
            if (status != TOKEN) {
                errorTone();
            }
            status = TOKEN;          // wait for new settings
        } else if (code >= 400 && code < 500 && isAction(msg)) {
            Diag.error("HTTP " + code.toString() + ", dropped");
            _queue.remove(msg as Dictionary);  // the board will never accept it: drop
            showError(Tr.t("REJECTED") + " " + code);
            status = ONLINE;
        } else {
            if (status != OFFLINE) {
                Diag.error("offline (HTTP " + code.toString() + ")");
                errorTone();         // once when the board goes away, not on every retry
            }
            status = OFFLINE;        // network error or 5xx: retry the same seq
            // A 4xx on a sync (a wrong URL) will not heal in 3 s: every 30 s.
            _nextRetryS = now + (code >= 400 && code < 500 ? 30 : RETRY_EVERY_S);
        }
        if (status == ONLINE) {
            pump();
        }
        WatchUi.requestUpdate();
    }

    // ---- Timer: countdown redraw, polling, retries --------------------------------

    function onTick() as Void {
        var now = nowS();
        Diag.sample();
        _launching = false;
        if (_bleStartSoon) {
            _bleStartSoon = false;
            if (_ble != null && _bleCode >= 0) {
                startBle();
            }
        }
        if (_recorder != null) {
            (_recorder as Recorder).tick();  // deferred activity start
        }
        askServeIfShown();
        breakAlert(now);
        if (_seaBuzzLeft > 0 && now >= _seaNextBuzzS) {
            _seaBuzzLeft--;
            _seaNextBuzzS = now + 45;
            alert([1000, 300, 1000, 300, 1000], Attention.TONE_TIME_ALERT);
        }
        if (_local != null) {
            if (state != null && (state["tl"] != null || state["bt"] != null)) {
                publish((_local as LocalBoard).snapshot());  // the countdown runs out on the watch
            }
        } else if (_inFlight == null) {
            if (status == OFFLINE && now >= _nextRetryS) {
                if (_queue.size() > 0) {
                    pump();
                } else {
                    sync();
                }
            } else if (status == ONLINE && _ble == null && _syncEveryS > 0 && now >= _nextSyncS) {
                sync();  // over Bluetooth the board pushes every change (and the clock) itself
            }
        }
        if (error != null && now >= errorUntil) {
            error = null;
        }
        WatchUi.requestUpdate();  // countdown and status line
    }

    // ---- New state: alerts and the recording --------------------------------------

    private function publish(next as Dictionary) as Void {
        // The board's state each second would replace "1 s left" just before it
        // runs out: the end of the break is due with the next one.
        breakAlert(nowS() + 1);
        var prev = state;
        state = next;
        stateAtS = nowS();
        if (prev != null) {
            if (!_sea) {
                alertFor(prev, next);  // not for the games others play while you swim
            } else if (_local == null) {
                seaCallFor(prev, next);
            }
        }
        if (_recorder != null) {
            (_recorder as Recorder).update(next, myTeam());
        }
    }

    //! A distinct buzz (and tone) when a point makes a side switch due, wins a
    //! set or ends the match. Only for a new point, not on undo or a new match.
    private function alertFor(prev as Dictionary, next as Dictionary) as Void {
        var setsBefore = num(prev, "sa") + num(prev, "sb");
        var setsAfter = num(next, "sa") + num(next, "sb");
        if (setsAfter > setsBefore && next["win"] == null) {
            askServe = true;  // asked from onTick while the score screen shows
        } else if (setsAfter != setsBefore || num(prev, "a") != num(next, "a") || num(prev, "b") != num(next, "b")) {
            askServe = false;  // undone, the next set already started, or a new match: no question now
        }
        // A new point in the same set (or the first of the next one) that
        // moved the serve to the other team: highlight; anything else
        // (same server, undo, set end, new match) clears it.
        var rallies = num(next, "a") + num(next, "b");
        var newPoint = setsAfter == setsBefore &&
                       ((num(next, "set") == num(prev, "set") && rallies > num(prev, "a") + num(prev, "b")) ||
                        (num(next, "set") > num(prev, "set") && rallies > 0));
        var sideOut = newPoint && next["win"] == null && prev["srv"] != null && next["srv"] != null &&
                      !(next["srv"] as String).equals(prev["srv"] as String);
        _sideOutUntilS = sideOut ? nowS() + SIDE_OUT_S : 0;
        var buzzed = false;
        if (setting("Alerts", true)) {
            var pointsBefore = num(prev, "a") + num(prev, "b") + setsBefore * 1000;
            var pointsAfter = rallies + setsAfter * 1000;
            buzzed = true;
            if (next["win"] != null && prev["win"] == null) {
                alert([600, 300, 600, 300, 600], Attention.TONE_SUCCESS);  // match over
            } else if (setsAfter > setsBefore) {
                alert([600], Attention.TONE_LAP);                          // set won
            } else if (next["sw"] == true && pointsAfter > pointsBefore) {
                alert([150, 150, 150], Attention.TONE_ALERT_HI);           // switch sides
            } else {
                buzzed = false;
            }
        }
        if (sideOut && !buzzed && setting("SideOutBuzz", false) && (Attention has :vibrate)) {
            // Three quick ticks, no tone: unlike every other alert.
            Attention.vibrate([new Attention.VibeProfile(100, 70), new Attention.VibeProfile(0, 90),
                               new Attention.VibeProfile(100, 70), new Attention.VibeProfile(0, 90),
                               new Attention.VibeProfile(100, 70)]);
        }
    }

    // ---- "Into the sea": calling the swimmer back ----------------------------------

    function seaStart() as Void {
        _sea = true;
        callBack(null);
    }

    function seaEnd() as Void {
        _sea = false;
        callBack(null);
    }

    //! A tournament game ended (the next one may be yours), your game started
    //! ("Tournament player #"; any game without it), or play resumed on the
    //! board. Only from a board: watch only has no one else to start play.
    private function seaCallFor(prev as Dictionary, next as Dictionary) as Void {
        var call = null;
        var was = prev["tq"] == true;
        var waits = next["tq"] == true;
        var tg = next["tg"];
        if (tg instanceof String) {
            if (waits && !was) {
                call = Tr.t("NEXT GAME");
            } else if (!waits && (was || !tg.equals(prev["tg"] as String?))) {
                // Started, or another game already under way when the link
                // came back (Bluetooth drops under water).
                var p = Application.Properties.getValue("TourPlayer");
                var tp = next["tp"];
                if (!(p instanceof Number && p > 0)) {
                    call = Tr.t("GAME ON");
                } else if (tp instanceof String && tp.find(p.toString()) != null) {
                    call = Tr.t("YOUR GAME");
                }
            }
        } else if (seaCall == null && next["win"] == null &&
                   (num(next, "a") + num(next, "b") > num(prev, "a") + num(prev, "b") || num(next, "set") > num(prev, "set") ||
                    (prev["win"] != null && num(next, "a") + num(next, "b") > 0))) {  // a new match already under way
            call = Tr.t("GAME ON");
        }
        if (call != null) {
            callBack(call);
        }
    }

    //! Shows `call` on the sea screen and buzzes now and twice more, 45 s
    //! apart (easy to miss while swimming); null clears it.
    private function callBack(call as String?) as Void {
        seaCall = call;
        _seaBuzzLeft = call != null ? 3 : 0;
        _seaNextBuzzS = 0;
    }

    //! Buzz once when the break timer runs out (counted down on the watch
    //! between syncs). A break ended early (point, stop) never gets here: its
    //! state has no "bt" any more.
    private function breakAlert(now as Number) as Void {
        var bt = state != null ? state["bt"] : null;
        if (!(bt instanceof Number)) {
            return;
        }
        var end = stateAtS + bt;
        if (now >= end && (end - _breakBuzzedAt).abs() > 5) {  // once per break, despite sync jitter
            _breakBuzzedAt = end;
            if (_sea) {
                callBack(Tr.t("BREAK OVER"));
            } else if (setting("Alerts", true)) {
                alert([800, 300, 800], Attention.TONE_TIME_ALERT);
            }
        }
    }

    //! Vibration pattern (on, off, on, ... ms) and a tone.
    private function alert(pattern as Array<Number>, tone as Attention.Tone) as Void {
        if (Attention has :vibrate) {
            var profile = [] as Array<Attention.VibeProfile>;
            for (var i = 0; i < pattern.size(); i++) {
                profile.add(new Attention.VibeProfile(i % 2 == 0 ? 100 : 0, pattern[i]));
            }
            Attention.vibrate(profile);
        }
        if (Attention has :playTone) {
            Attention.playTone(tone);
        }
    }

    // ---- Helpers -----------------------------------------------------------------

    private function num(s as Dictionary, key as String) as Number {
        var v = s[key];
        return v instanceof Number ? v : 0;
    }

    private function intSetting(key as String, fallback as Number) as Number {
        var v = Application.Properties.getValue(key);
        return v instanceof Number ? v : fallback;
    }

    //! An intent (point, undo, ...), not a sync. Strings are compared with
    //! equals(): == / != compare object references in Monkey C.
    private function isAction(msg as Dictionary?) as Boolean {
        if (msg == null) {
            return false;
        }
        return (msg["seq"] != null) as Boolean;  // sync has none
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

    //! Seconds left of the break timer (board or watch only), counted down
    //! locally between syncs; null when none runs.
    function breakLeft() as Number? {
        var bt = state != null ? state["bt"] : null;
        if (!(bt instanceof Number)) {
            return null;
        }
        var left = bt - (nowS() - stateAtS);
        return left > 0 ? left : null;
    }

    //! One status line (about 14 characters at this font size).
    private function shortError(e as String) as String {
        var tr = Tr.error(e);  // known texts, translated
        if (tr != null) {
            return tr;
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
