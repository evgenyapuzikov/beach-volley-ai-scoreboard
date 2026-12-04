// SPDX-License-Identifier: MIT
//
// Standalone scoring on the watch, used ONLY when no board URL is set (no
// scoreboard, no phone). With a board, the board's MatchEngine is the single
// source of truth (CLAUDE.md invariant #1) and this class is not used.
//
// A small subset of the beach rules: points to win (win by two), best of 1 or
// 3 (deciding set to 15), side switches (standard: every 7 points of the set
// total, 5 in a set to 15; or every N; or never), the first serving team,
// side-outs and the serving order per team, one timeout per team and set
// (30 s), undo, and the match clock ("el"). It produces the same compact state as the board's
// watch protocol ("s", docs/watch_protocol.md), so the screen is the same.
//
// Undo keeps the match start ("base") and a list of small event codes (a
// point or a counted timeout), and replays all but the last one. A full state
// copy per point (the first version) ran out of the Instinct 2's 96 KB at
// about 25 points; an event is one Number.

import Toybox.Application;
import Toybox.Lang;
import Toybox.Time;

class LocalBoard {
    const TIMEOUT_S = 30;
    const MAX_EVENTS = 400;  // 3 long sets; older events are folded into the base

    // Event codes.
    const EV_POINT_A = 1;
    const EV_POINT_B = 2;
    const EV_TIMEOUT_A = 3;
    const EV_TIMEOUT_B = 4;
    const EV_SERVE_A = 5;  // first server chosen (at 0-0 or between sets)
    const EV_SERVE_B = 6;

    var state as Dictionary = {};
    private var _base as Dictionary = {};                    // state at the match start
    private var _baseDirty as Boolean = true;                // _base changed since save()
    private var _events as Array<Number> = [] as Array<Number>;
    private var _replaying as Boolean = false;
    private var _points as Number = 21;
    private var _bestOf as Number = 1;
    private var _players as Number = 2;
    private var _switchEvery as Number = -1;  // -1 standard (7 / 5), 0 never, N every N, 100 + N once at N
    private var _first as String = "A";       // team serving first in set 1

    function initialize(points as Number, bestOf as Number, players as Number, switchEvery as Number,
                        first as String) {
        Application.Storage.deleteValue("localHist");  // the first version's state copies (too big)
        var saved = Application.Storage.getValue("local");
        if (saved instanceof Dictionary && saved["to"] instanceof Number && saved["t0"] instanceof Number) {
            state = saved as Dictionary;
            if (state["points"] instanceof Number) {
                _points = state["points"] as Number;
            }
            var base = Application.Storage.getValue("localBase");
            var ev = Application.Storage.getValue("localEv");
            if (base instanceof Dictionary && ev instanceof Array) {
                _base = base;
                _baseDirty = false;
                _events = ev as Array<Number>;
            } else {
                _base = copy(state);  // saved by the first version: undo back to here only
            }
        }
        _first = first.equals("B") ? "B" : "A";  // configure() keeps a serve chosen at 0-0
        configure(points, bestOf, players, switchEvery, first);
    }

    //! Match settings: at once if no point has been played yet (or there is
    //! no match). During a match, changing winning points also applies at once
    //! if the current set is not already decided; all other settings apply with
    //! the next new match. A first server chosen at 0-0 ("New match": We / They
    //! serve) stays unless the first-serve setting itself changed.
    function configure(points as Number, bestOf as Number, players as Number, switchEvery as Number,
                       first as String) as Void {
        var prevFirst = _first;
        var prevPoints = _points;
        _points = points < 5 ? 5 : (points > 99 ? 99 : points);
        _bestOf = bestOf == 3 ? 3 : 1;
        _players = players < 1 ? 1 : (players > 4 ? 4 : players);
        _switchEvery = switchEvery < 0 ? -1 : (switchEvery > 199 ? 199 : switchEvery);
        _first = first.equals("B") ? "B" : "A";
        if (!(state["to"] instanceof Number) || notStarted()) {
            var chosen = state["first"];
            reset();
            if (_first.equals(prevFirst) && chosen instanceof String && !chosen.equals(_first)) {
                setFirst(chosen);
                _base = copy(state);
            }
        } else if (_points != prevPoints && state["win"] == null) {
            var a = state["a"] as Number;
            var b = state["b"] as Number;
            var hi = a > b ? a : b;
            var lo = a > b ? b : a;
            var alreadyWon = state["over"] != true && hi >= _points && hi - lo >= 2;
            if (!alreadyWon) {
                state["points"] = _points;
                if (state["over"] != true) {
                    state["to"] = _points;
                    updatePoints();
                }
                // Fold the settings change into the undo base (like MatchEngine::update_config)
                // so undo stays consistent from this point forward.
                _base = copy(state);
                _events = [] as Array<Number>;
                _baseDirty = true;
            }
        }
    }

    function notStarted() as Boolean {
        if (state["a"] != 0 || state["b"] != 0 || state["sa"] != 0 || state["sb"] != 0 ||
            state["set"] != 1 || _events.size() > 0) {
            return false;
        }
        return true;
    }

    function save() as Void {
        Application.Storage.setValue("local", state as Dictionary<Application.Storage.KeyType, Application.Storage.ValueType>);
        if (_baseDirty) {  // changes only at a new match or when old events are folded in
            Application.Storage.setValue("localBase", _base as Dictionary<Application.Storage.KeyType, Application.Storage.ValueType>);
            _baseDirty = false;
        }
        Application.Storage.setValue("localEv", _events as Array<Application.Storage.ValueType>);
    }

    //! Undo steps available (diagnostics).
    function eventCount() as Number {
        return _events.size();
    }

    //! Applies one watch-protocol intent: {"do": ..., "team": ...}.
    //! Returns {"ok": true} or {"ok": false, "error": "..."}.
    function apply(what as String, team as String?) as Dictionary {
        if (what.equals("point")) {
            return point(team != null ? team : "A");
        } else if (what.equals("undo")) {
            if (_events.size() == 0) {
                return {"ok" => false, "error" => "nothing_to_undo"};
            }
            undo();
        } else if (what.equals("timeout")) {
            return timeout(team);
        } else if (what.equals("serve")) {
            return serve(team != null ? team : "A");
        } else if (what.equals("end_timeout") || what.equals("stop_timer")) {
            state["toAt"] = null;  // like the board: either ends the countdown
            state["btEnd"] = null;
        } else if (what.equals("new_match")) {
            reset();
        }
        return {"ok" => true};
    }

    //! Break timer (watch protocol "timer"), 10 s .. 10 min. Not undoable.
    function startBreak(seconds as Number) as Dictionary {
        if (seconds < 10 || seconds > 600) {
            return {"ok" => false, "error" => "timer: 10 s .. 10 min"};
        }
        state["toAt"] = null;  // replaces a running timeout
        state["btEnd"] = Time.now().value() + seconds;
        return {"ok" => true};
    }

    //! The compact state with the timeout's and break's seconds left filled in.
    function snapshot() as Dictionary {
        var s = copy(state);
        var now = Time.now().value();
        var at = state["toAt"];
        var left = at instanceof Number ? TIMEOUT_S - (now - at) : 0;
        s["tl"] = left > 0 ? left : null;
        var end = state["btEnd"];
        var bleft = end instanceof Number ? end - now : 0;
        s["bt"] = bleft > 0 ? bleft : null;
        var t0 = state["t0"];
        var t1 = state["t1"];
        s["el"] = t0 instanceof Number ? (t1 instanceof Number ? t1 : now) - t0 : null;
        return s;
    }

    // ---- Rules ---------------------------------------------------------------------

    //! Back to the base, replay every event but the last. Running countdowns
    //! (timeout, break) and the match start time stay as they were.
    private function undo() as Void {
        var toAt = state["toAt"];
        var btEnd = state["btEnd"];
        var keep = _events.slice(0, _events.size() - 1) as Array<Number>;
        state = copy(_base);
        _events = [] as Array<Number>;
        _replaying = true;
        for (var i = 0; i < keep.size(); i++) {
            applyEvent(keep[i]);
        }
        _replaying = false;
        _events = keep;
        state["toAt"] = toAt;
        state["btEnd"] = btEnd;
    }

    private function record(e as Number) as Void {
        if (_replaying) {
            return;
        }
        _events.add(e);
        if (_events.size() > MAX_EVENTS) {
            // Fold the oldest event into the base (replay it on the base).
            var current = state;
            state = _base;
            _replaying = true;
            applyEvent(_events[0]);
            _replaying = false;
            _base = state;
            _baseDirty = true;
            state = current;
            _events = _events.slice(1, null) as Array<Number>;
        }
    }

    private function applyEvent(e as Number) as Void {
        if (e == EV_POINT_A || e == EV_POINT_B) {
            point(e == EV_POINT_A ? "A" : "B");
        } else if (e == EV_SERVE_A || e == EV_SERVE_B) {
            serve(e == EV_SERVE_A ? "A" : "B");
        } else {
            timeout(e == EV_TIMEOUT_A ? "A" : "B");
        }
    }

    //! Who serves first: at 0-0 of a set, or between sets (then the next set
    //! starts now, as on the board). Undoable, except at the very start of
    //! the match: there it is part of the match setup (the base), so settings
    //! still apply at once and there is nothing to undo.
    private function serve(team as String) as Dictionary {
        var s = state;
        if (s["win"] != null) {
            return {"ok" => false, "error" => "match_over"};
        }
        if (!_replaying && notStarted()) {
            setFirst(team);
            _base = copy(state);
            _baseDirty = true;
            return {"ok" => true};
        }
        if (s["over"] == true) {
            s["srv"] = team;
            nextSet();  // the first server of the new set is "srv"
        } else if ((s["a"] as Number) != 0 || (s["b"] as Number) != 0) {
            return {"ok" => false, "error" => "only at the start of a set"};
        }
        setFirst(team);
        record(team.equals("A") ? EV_SERVE_A : EV_SERVE_B);
        return {"ok" => true};
    }

    private function setFirst(team as String) as Void {
        var s = state;
        s["srv"] = team;
        s["first"] = team;
        s["pa"] = team.equals("A") ? 1 : 0;
        s["pb"] = team.equals("B") ? 1 : 0;
        updateServer();
        updatePoints();
    }

    private function reset() as Void {
        _events = [] as Array<Number>;
        state = {
            "a" => 0, "b" => 0, "sa" => 0, "sb" => 0, "set" => 1, "to" => _points,
            "srv" => _first, "first" => _first, "pa" => _first.equals("A") ? 1 : 0,
            "pb" => _first.equals("B") ? 1 : 0, "p" => _players >= 2 ? 1 : 0,
            "switch" => _switchEvery, "t0" => Time.now().value(), "t1" => null,
            "left" => "A", "na" => "Team A", "nb" => "Team B", "sp" => null, "mp" => null,
            "sw" => false, "ta" => 0, "tb" => 0, "toAt" => null, "btEnd" => null, "win" => null,
            "over" => false, "bestOf" => _bestOf, "players" => _players, "points" => _points
        };
        _base = copy(state);
        _baseDirty = true;
    }

    private function point(team as String) as Dictionary {
        if (state["win"] != null) {
            return {"ok" => false, "error" => "match_over"};
        }
        var s = state;
        if (s["over"] == true) {
            nextSet();
        }
        s["toAt"] = null;  // a point ends a running timeout or break
        s["btEnd"] = null;
        var mine = team.equals("A") ? "a" : "b";
        var theirs = team.equals("A") ? "b" : "a";
        if (!team.equals(s["srv"] as String)) {  // side-out: the next server of that team
            s["srv"] = team;
            var key = team.equals("A") ? "pa" : "pb";
            var n = s["players"] as Number;
            var cur = s[key] as Number;
            s[key] = cur == 0 ? 1 : (cur % n) + 1;
        }
        s[mine] = (s[mine] as Number) + 1;
        var a = s["a"] as Number;
        var b = s["b"] as Number;
        var to = s["to"] as Number;
        var hi = s[mine] as Number;
        var lo = s[theirs] as Number;
        s["sw"] = false;
        if (hi >= to && hi - lo >= 2) {  // set won
            var setsKey = team.equals("A") ? "sa" : "sb";
            s[setsKey] = (s[setsKey] as Number) + 1;
            if ((s[setsKey] as Number) * 2 > (s["bestOf"] as Number)) {
                s["win"] = team;
                s["t1"] = _replaying ? s["t1"] : Time.now().value();  // the match clock stops
            } else {
                s["over"] = true;  // the next point starts the next set
                s["srv"] = other(s["first"] as String);  // the team that received first serves first
            }
        } else {
            var every = s["switch"];
            var interval = every instanceof Number && every >= 0 ? every : (to >= 21 ? 7 : 5);
            var due = false;
            if (interval >= 100) {
                due = hi == interval - 100 && lo < hi;  // once: the point that first brings a team to N
            } else {
                due = interval > 0 && (a + b) % interval == 0;
            }
            if (due) {
                s["sw"] = true;
                s["left"] = other(s["left"] as String);
            }
        }
        updateServer();
        updatePoints();
        record(team.equals("A") ? EV_POINT_A : EV_POINT_B);
        return {"ok" => true};
    }

    private function nextSet() as Void {
        var s = state;
        s["set"] = (s["set"] as Number) + 1;
        s["a"] = 0;
        s["b"] = 0;
        s["over"] = false;
        s["ta"] = 0;
        s["tb"] = 0;
        var deciding = (s["bestOf"] as Number) == 3 && (s["set"] as Number) == 3;
        s["to"] = deciding ? 15 : (s["points"] as Number);
        s["first"] = s["srv"];  // chosen when the last set ended
        var first = s["srv"] as String;
        s["pa"] = first.equals("A") ? 1 : 0;
        s["pb"] = first.equals("B") ? 1 : 0;
    }

    private function timeout(team as String?) as Dictionary {
        if (state["win"] != null || state["over"] == true) {
            return {"ok" => false, "error" => "a timeout is only possible during a set"};
        }
        if (team != null) {
            var key = team.equals("A") ? "ta" : "tb";
            if ((state[key] as Number) >= 1) {
                return {"ok" => false, "error" => "no timeouts left"};
            }
            state[key] = (state[key] as Number) + 1;
            record(team.equals("A") ? EV_TIMEOUT_A : EV_TIMEOUT_B);
        }
        state["toAt"] = Time.now().value();
        state["btEnd"] = null;  // a timeout replaces a running break
        return {"ok" => true};
    }

    //! "p": the serving player's number (0 = no numbers with 1 player).
    private function updateServer() as Void {
        var s = state;
        if ((s["players"] as Number) < 2) {
            s["p"] = 0;
            return;
        }
        if (s["over"] == true) {
            s["p"] = 1;  // the next set starts each team's order again
            return;
        }
        var key = (s["srv"] as String).equals("A") ? "pa" : "pb";
        var cur = s[key] as Number;
        s["p"] = cur == 0 ? 1 : cur;
    }

    //! Set point / match point ("A", "B", "AB" or null), as on the board.
    private function updatePoints() as Void {
        var s = state;
        s["sp"] = null;
        s["mp"] = null;
        if (s["win"] != null || s["over"] == true) {
            return;
        }
        var sp = "";
        var mp = "";
        var to = s["to"] as Number;
        var need = (s["bestOf"] as Number) / 2 + 1;
        var teams = ["A", "B"];
        for (var i = 0; i < 2; i++) {
            var t = teams[i];
            var mine = (s[t.equals("A") ? "a" : "b"] as Number) + 1;
            var theirs = s[t.equals("A") ? "b" : "a"] as Number;
            if (mine >= to && mine - theirs >= 2) {
                sp += t;
                if ((s[t.equals("A") ? "sa" : "sb"] as Number) + 1 >= need) {
                    mp += t;
                }
            }
        }
        s["sp"] = sp.length() > 0 ? sp : null;
        s["mp"] = mp.length() > 0 ? mp : null;
    }

    private function copy(d as Dictionary) as Dictionary {
        var out = {};
        var keys = d.keys();
        for (var i = 0; i < keys.size(); i++) {
            out[keys[i]] = d[keys[i]];
        }
        return out;
    }
}
