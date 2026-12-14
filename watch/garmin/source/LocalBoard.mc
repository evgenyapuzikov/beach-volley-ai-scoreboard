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
// (30 s), undo, and the match clock ("el"). snapshot() produces the same
// compact state as the board's watch protocol ("s", docs/watch_protocol.md),
// so the screen is the same.
//
// Memory (MEMORY_OPTIMIZATION.md): the state is an array of 24 Numbers (the
// L_* fields below), not a dictionary; set point, match point and the
// serving player's number are worked out only for the screen (snapshot).
// Undo keeps the match start ("base") and one byte per event (a point, a
// counted timeout or a chosen first server), and replays all but the last.
// 1.10.0 and earlier saved dictionaries: such a match is dropped (0-0).

import Toybox.Application;
import Toybox.Lang;
import Toybox.Time;

// Fields of LocalBoard.state. Teams: 1 = A, 2 = B, 0 = none. Per-team
// fields come in pairs, A then B (index: L_A - 1 + team). Flags are 0 / 1,
// times are seconds (Time.now), 0 = not set.
enum {
    L_A, L_B,            // points in the current set
    L_SA, L_SB,          // sets won
    L_TA, L_TB,          // timeouts taken in this set
    L_PA, L_PB,          // the team's current server in its order (0 = not served yet)
    L_SET, L_TO,         // set number, points to win it
    L_SRV, L_FIRST,      // serving team; team that served first in this set
    L_LEFT, L_SW,        // team on the left; side switch on the last point
    L_WIN, L_OVER,       // match winner; set won, the next point starts the next set
    L_T0, L_T1,          // match start; match end (the clock stops)
    L_TOAT, L_BTEND,     // timeout started; break timer ends
    L_SWITCH,            // -1 standard (7 / 5), 0 never, N every N, 100 + N once at N
    L_BESTOF, L_PLAYERS, L_POINTS,  // match settings
    L_FIELDS
}

class LocalBoard {
    const TIMEOUT_S = 30;
    const MAX_EVENTS = 400;  // 3 long sets; older events are folded into the base

    // Events (one byte each): 1 / 2 point A / B, 3 / 4 counted timeout A / B,
    // 5 / 6 first server A / B (at 0-0 of a set, or between sets).

    var state as Array<Number> = [] as Array<Number>;
    private var _base as Array<Number> = [] as Array<Number>;  // state at the match start
    private var _baseDirty as Boolean = true;                    // _base changed since save()
    private var _events as ByteArray = []b;
    private var _replaying as Boolean = false;
    private var _points as Number = 21;
    private var _bestOf as Number = 1;
    private var _players as Number = 2;
    private var _switchEvery as Number = -1;
    private var _first as Number = 1;  // team serving first in set 1

    function initialize(points as Number, bestOf as Number, players as Number, switchEvery as Number,
                        first as String) {
        var saved = Application.Storage.getValue("local");
        var base = Application.Storage.getValue("localBase");
        var ev = Application.Storage.getValue("localEv");
        if (saved instanceof Array && saved.size() == L_FIELDS && base instanceof Array && base.size() == L_FIELDS &&
            ev instanceof ByteArray) {
            state = saved as Array<Number>;
            _base = base as Array<Number>;
            _baseDirty = false;
            _events = ev;
        }
        _first = team(first);  // configure() keeps a serve chosen at 0-0
        configure(points, bestOf, players, switchEvery, first);
    }

    //! Match settings: at once if no point has been played yet (or there is
    //! no match). During a match, side switches apply at once and winning
    //! points too if the current set is not already decided (otherwise with
    //! the next settings change that can, or the next match; a deciding third
    //! set stays at 15); all other settings apply with the next new match. A first server chosen at 0-0 ("New match": We /
    //! They serve) stays unless the first-serve setting itself changed. Called
    //! on every settings change: unchanged match settings change nothing (a
    //! break timer at 0-0 keeps running, the undo list stays).
    function configure(points as Number, bestOf as Number, players as Number, switchEvery as Number,
                       first as String) as Void {
        var prevFirst = _first;
        _points = points < 5 ? 5 : (points > 99 ? 99 : points);
        _bestOf = bestOf == 3 ? 3 : 1;
        _players = players < 1 ? 1 : (players > 4 ? 4 : players);
        _switchEvery = switchEvery < 0 ? -1 : (switchEvery > 199 ? 199 : switchEvery);
        _first = team(first);
        var s = state;
        if (s.size() > 0 && s[L_POINTS] == _points && s[L_BESTOF] == _bestOf && s[L_PLAYERS] == _players &&
            s[L_SWITCH] == _switchEvery && _first == prevFirst) {
            return;
        }
        if (s.size() == 0 || notStarted()) {
            var chosen = s.size() > 0 ? s[L_FIRST] : 0;
            reset();
            if (_first == prevFirst && chosen != 0 && chosen != _first) {
                setFirst(chosen);
                _base = state.slice(0, null);
            }
        } else if (s[L_WIN] == 0) {
            var changed = false;
            if (_points != s[L_POINTS]) {
                var a = s[L_A];
                var b = s[L_B];
                var hi = a > b ? a : b;
                var lo = a > b ? b : a;
                var deciding = s[L_BESTOF] == 3 && s[L_SET] == 3;  // stays at 15
                if (deciding || s[L_OVER] == 1 || hi < _points || hi - lo < 2) {  // the set is not already won
                    s[L_POINTS] = _points;
                    if (s[L_OVER] == 0 && !deciding) {
                        s[L_TO] = _points;
                    }
                    changed = true;
                }
            }
            if (_switchEvery != s[L_SWITCH]) {  // the next switch at the next multiple
                s[L_SWITCH] = _switchEvery;
                changed = true;
            }
            if (changed) {
                // Fold the settings change into the undo base (like MatchEngine::update_config)
                // so undo stays consistent from this point forward.
                _base = s.slice(0, null);
                _events = []b;
                _baseDirty = true;
            }
        }
    }

    function notStarted() as Boolean {
        var s = state;
        return s[L_A] == 0 && s[L_B] == 0 && s[L_SA] == 0 && s[L_SB] == 0 && s[L_SET] == 1 && _events.size() == 0;
    }

    function save() as Void {
        Application.Storage.setValue("local", state as Array<Application.Storage.ValueType>);
        if (_baseDirty) {  // changes only at a new match or when old events are folded in
            Application.Storage.setValue("localBase", _base as Array<Application.Storage.ValueType>);
            _baseDirty = false;
        }
        Application.Storage.setValue("localEv", _events);
    }

    //! Undo steps available (diagnostics).
    function eventCount() as Number {
        return _events.size();
    }

    //! Applies one watch-protocol intent: {"do": ..., "team": ...}.
    //! Returns {"ok": true} or {"ok": false, "error": "..."}.
    function apply(what as String, team as String?) as Dictionary {
        var t = team != null && team.equals("B") ? 2 : 1;
        if (what.equals("point")) {
            return point(t);
        } else if (what.equals("undo")) {
            if (_events.size() == 0) {
                return {"ok" => false, "error" => "nothing_to_undo"};
            }
            undo();
        } else if (what.equals("timeout")) {
            return timeout(team != null ? t : 0);
        } else if (what.equals("serve")) {
            return serve(t);
        } else if (what.equals("end_timeout") || what.equals("stop_timer")) {
            state[L_TOAT] = 0;  // like the board: either ends the countdown
            state[L_BTEND] = 0;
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
        state[L_TOAT] = 0;  // replaces a running timeout
        state[L_BTEND] = Time.now().value() + seconds;
        return {"ok" => true};
    }

    //! The board's compact state ("s" in the watch protocol) for the screen:
    //! set / match point, the serving player's number and the seconds left of
    //! a timeout or break are worked out here.
    function snapshot() as Dictionary {
        var s = state;
        var now = Time.now().value();
        var over = s[L_OVER] == 1;
        var sp = "";
        var mp = "";
        if (s[L_WIN] == 0 && !over) {
            for (var t = 1; t <= 2; t++) {
                var mine = s[t - 1] + 1;  // after one more point
                if (mine >= s[L_TO] && mine - s[2 - t] >= 2) {
                    sp += name(t);
                    if (s[L_SA - 1 + t] + 1 > s[L_BESTOF] / 2) {
                        mp += name(t);
                    }
                }
            }
        }
        // The serving player's number: 0 = no numbers (1 player); a new set
        // starts each team's order again.
        var p = s[L_PA - 1 + s[L_SRV]];
        p = s[L_PLAYERS] < 2 ? 0 : (over || p == 0 ? 1 : p);
        var tl = s[L_TOAT] > 0 ? TIMEOUT_S - (now - s[L_TOAT]) : 0;
        var bt = s[L_BTEND] > 0 ? s[L_BTEND] - now : 0;
        return {
            "a" => s[L_A], "b" => s[L_B], "sa" => s[L_SA], "sb" => s[L_SB], "set" => s[L_SET],
            "to" => s[L_TO], "srv" => name(s[L_SRV]), "p" => p, "left" => name(s[L_LEFT]),
            "sw" => s[L_SW] == 1, "ta" => s[L_TA], "tb" => s[L_TB], "win" => name(s[L_WIN]),
            "sp" => sp.length() > 0 ? sp : null, "mp" => mp.length() > 0 ? mp : null,
            "tl" => tl > 0 ? tl : null, "bt" => bt > 0 ? bt : null,
            "el" => (s[L_T1] > 0 ? s[L_T1] : now) - s[L_T0]
        };
    }

    // ---- Rules ---------------------------------------------------------------------

    //! Back to the base, replay every event but the last. Running countdowns
    //! (timeout, break) and the match start time stay as they were.
    private function undo() as Void {
        var toAt = state[L_TOAT];
        var btEnd = state[L_BTEND];
        var keep = _events.slice(0, _events.size() - 1);
        state = _base.slice(0, null);
        _replaying = true;
        for (var i = 0; i < keep.size(); i++) {
            applyEvent(keep[i] as Number);
        }
        _replaying = false;
        _events = keep;
        state[L_TOAT] = toAt;
        state[L_BTEND] = btEnd;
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
            applyEvent(_events[0] as Number);
            _replaying = false;
            _base = state;
            _baseDirty = true;
            state = current;
            _events = _events.slice(1, null);
        }
    }

    private function applyEvent(e as Number) as Void {
        if (e <= 2) {
            point(e);
        } else if (e <= 4) {
            timeout(e - 2);
        } else {
            serve(e - 4);
        }
    }

    //! Who serves first: at 0-0 of a set, or between sets (then the next set
    //! starts now, as on the board). Undoable, except at the very start of
    //! the match: there it is part of the match setup (the base), so settings
    //! still apply at once and there is nothing to undo.
    private function serve(t as Number) as Dictionary {
        var s = state;
        if (s[L_WIN] != 0) {
            return {"ok" => false, "error" => "match_over"};
        }
        if (!_replaying && notStarted()) {
            setFirst(t);
            _base = s.slice(0, null);
            _baseDirty = true;
            return {"ok" => true};
        }
        if (s[L_OVER] == 1) {
            nextSet();
        } else if (s[L_A] != 0 || s[L_B] != 0) {
            return {"ok" => false, "error" => "only at the start of a set"};
        }
        setFirst(t);
        record(4 + t);
        return {"ok" => true};
    }

    //! Team t serves first in this set: its order starts at player 1.
    private function setFirst(t as Number) as Void {
        var s = state;
        s[L_SRV] = t;
        s[L_FIRST] = t;
        s[L_PA] = 2 - t;
        s[L_PB] = t - 1;
    }

    private function reset() as Void {
        _events = []b;
        var t = _first;
        state = [0, 0, 0, 0, 0, 0, 2 - t, t - 1, 1, _points, t, t, 1, 0, 0, 0,
                 Time.now().value(), 0, 0, 0, _switchEvery, _bestOf, _players, _points] as Array<Number>;
        _base = state.slice(0, null);
        _baseDirty = true;
    }

    private function point(t as Number) as Dictionary {
        var s = state;
        if (s[L_WIN] != 0) {
            return {"ok" => false, "error" => "match_over"};
        }
        if (s[L_OVER] == 1) {
            nextSet();
        }
        s[L_TOAT] = 0;  // a point ends a running timeout or break
        s[L_BTEND] = 0;
        if (t != s[L_SRV]) {  // side-out: the next server of that team
            s[L_SRV] = t;
            var k = L_PA - 1 + t;
            s[k] = s[k] % s[L_PLAYERS] + 1;
        }
        var hi = s[t - 1] + 1;
        var lo = s[2 - t];
        s[t - 1] = hi;
        var to = s[L_TO];
        s[L_SW] = 0;
        if (hi >= to && hi - lo >= 2) {  // set won
            var k = L_SA - 1 + t;
            s[k] += 1;
            if (s[k] * 2 > s[L_BESTOF]) {
                s[L_WIN] = t;
                if (!_replaying) {
                    s[L_T1] = Time.now().value();  // the match clock stops
                }
            } else {
                s[L_OVER] = 1;  // the next point starts the next set
                s[L_SRV] = 3 - s[L_FIRST];  // the team that received first serves first
            }
        } else {
            var every = s[L_SWITCH];
            var interval = every >= 0 ? every : (to >= 21 ? 7 : 5);
            // Once: the point that first brings a team to N; or every N points of the set.
            if (interval >= 100 ? hi == interval - 100 && lo < hi : interval > 0 && (hi + lo) % interval == 0) {
                s[L_SW] = 1;
                s[L_LEFT] = 3 - s[L_LEFT];
            }
        }
        record(t);
        return {"ok" => true};
    }

    private function nextSet() as Void {
        var s = state;
        s[L_SET] += 1;
        s[L_A] = 0;
        s[L_B] = 0;
        s[L_TA] = 0;
        s[L_TB] = 0;
        s[L_OVER] = 0;
        s[L_TO] = s[L_BESTOF] == 3 && s[L_SET] == 3 ? 15 : s[L_POINTS];
        setFirst(s[L_SRV]);  // chosen when the last set ended
    }

    //! t: the team (counted, one per set), or 0 for a timeout nobody took.
    private function timeout(t as Number) as Dictionary {
        var s = state;
        if (s[L_WIN] != 0 || s[L_OVER] == 1) {
            return {"ok" => false, "error" => "a timeout is only possible during a set"};
        }
        if (t > 0) {
            var k = L_TA - 1 + t;
            if (s[k] >= 1) {
                return {"ok" => false, "error" => "no timeouts left"};
            }
            s[k] = 1;
            record(2 + t);
        }
        s[L_TOAT] = Time.now().value();
        s[L_BTEND] = 0;  // a timeout replaces a running break
        return {"ok" => true};
    }

    private function team(s as String) as Number {
        return s.equals("B") ? 2 : 1;
    }

    private function name(t as Number) as String? {
        return t == 1 ? "A" : (t == 2 ? "B" : null);
    }
}
