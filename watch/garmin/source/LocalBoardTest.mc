// SPDX-License-Identifier: MIT
//
// Unit tests for the standalone rules (LocalBoard). Compiled only into test
// builds: monkeyc --unit-test ... and monkeydo <prg> <device> -t (README).

import Toybox.Application;
import Toybox.Lang;
import Toybox.Test;

//! Helpers, only in test builds.
(:test)
class T {
    static function fresh(points as Number, bestOf as Number, players as Number) as LocalBoard {
        return freshWith(points, bestOf, players, -1, "A");
    }

    static function freshWith(points as Number, bestOf as Number, players as Number, switchEvery as Number,
                              first as String) as LocalBoard {
        var b = new LocalBoard(points, bestOf, players, switchEvery, first);
        b.apply("new_match", null);
        return b;
    }

    //! Equality by value (== compares string references in Monkey C).
    static function expect(actual as Object?, expected as Object?) as Void {
        var same = (actual == null || expected == null) ? actual == expected : (actual as Object).equals(expected);
        Test.assertMessage(same, "expected " + str(expected) + ", got " + str(actual));
    }

    static function scoreTimes(b as LocalBoard, team as String, n as Number) as Void {
        for (var i = 0; i < n; i++) {
            b.apply("point", team);
        }
    }

    static function at(d as Dictionary, key as String) as Object? {
        return d[key] as Object?;
    }

    //! The key fields of a state, to compare positions.
    static function key(b as LocalBoard) as String {
        var keys = ["a", "b", "sa", "sb", "set", "srv", "p", "left", "ta", "tb", "win", "sw"];
        var snap = b.snapshot();
        var out = "";
        for (var i = 0; i < keys.size(); i++) {
            out += str(at(snap, keys[i] as String)) + ",";
        }
        return out + b.state[L_OVER];
    }

    static function isTrue(v as Object?) as Boolean {
        return v instanceof Boolean && v;
    }

    static function hex(b as ByteArray) as String {
        var out = "";
        for (var i = 0; i < b.size(); i++) {
            out += (b[i] as Number).format("%02x");
        }
        return out;
    }

    static function str(v as Object?) as String {
        return v == null ? "null" : (v as Object).toString();
    }
}

(:test)
function localSideOutRotatesServers(logger as Logger) as Boolean {
    var b = T.fresh(21, 1, 2);
    var s = b.snapshot();
    T.expect(T.at(s, "srv"), "A");
    T.expect(T.at(s, "p"), 1);
    b.apply("point", "A");                 // A keeps serving
    T.expect(T.at(b.snapshot(), "p"), 1);
    b.apply("point", "B");                 // side-out: B player 1
    T.expect(T.at(b.snapshot(), "srv"), "B");
    T.expect(T.at(b.snapshot(), "p"), 1);
    b.apply("point", "A");                 // A player 2
    T.expect(T.at(b.snapshot(), "p"), 2);
    b.apply("point", "B");                 // B player 2
    T.expect(T.at(b.snapshot(), "p"), 2);
    b.apply("point", "A");                 // A player 1 again
    T.expect(T.at(b.snapshot(), "p"), 1);
    return true;
}

(:test)
function localSideSwitchEverySeven(logger as Logger) as Boolean {
    var b = T.fresh(21, 1, 2);
    T.scoreTimes(b, "A", 6);
    T.expect(T.at(b.snapshot(), "sw"), false);
    b.apply("point", "B");                 // total 7
    T.expect(T.at(b.snapshot(), "sw"), true);
    T.expect(T.at(b.snapshot(), "left"), "B");
    b.apply("point", "B");
    T.expect(T.at(b.snapshot(), "sw"), false);
    return true;
}

(:test)
function localWinByTwoAndMatchOver(logger as Logger) as Boolean {
    var b = T.fresh(21, 1, 1);
    T.scoreTimes(b, "A", 20);
    T.scoreTimes(b, "B", 20);
    T.expect(T.at(b.snapshot(), "sp"), null);   // 20-20: nobody can win next rally
    b.apply("point", "A");                    // 21-20
    T.expect(T.at(b.snapshot(), "mp"), "A");
    T.expect(T.at(b.snapshot(), "win"), null);
    b.apply("point", "A");                    // 22-20
    T.expect(T.at(b.snapshot(), "win"), "A");
    T.expect(T.at(b.snapshot(), "sa"), 1);
    var r = b.apply("point", "B");
    T.expect(T.at(r, "ok"), false);
    T.expect(T.at(r, "error"), "match_over");
    T.expect(T.at(b.snapshot(), "p"), 0);       // 1 player: no numbers
    return true;
}

(:test)
function localBestOfThreeDecidingSetTo15(logger as Logger) as Boolean {
    var b = T.fresh(21, 3, 2);
    T.scoreTimes(b, "A", 21);                  // set 1 to A; A served first
    T.expect(T.at(b.snapshot(), "sa"), 1);
    T.expect(T.at(b.snapshot(), "win"), null);
    T.expect(T.at(b.snapshot(), "srv"), "B");   // B received first: serves set 2
    b.apply("point", "B");                   // starts set 2
    T.expect(T.at(b.snapshot(), "set"), 2);
    T.expect(T.at(b.snapshot(), "a"), 0);
    T.expect(T.at(b.snapshot(), "b"), 1);
    T.scoreTimes(b, "B", 20);                  // set 2 to B
    T.expect(T.at(b.snapshot(), "sb"), 1);
    b.apply("point", "A");                   // set 3
    T.expect(T.at(b.snapshot(), "set"), 3);
    T.expect(T.at(b.snapshot(), "to"), 15);
    T.scoreTimes(b, "A", 4);                   // 5-0: switch every 5 in a set to 15
    T.expect(T.at(b.snapshot(), "sw"), true);
    T.scoreTimes(b, "A", 9);                   // 14-0: match point
    T.expect(T.at(b.snapshot(), "mp"), "A");
    b.apply("point", "A");
    T.expect(T.at(b.snapshot(), "win"), "A");
    return true;
}

(:test)
function localUndoAndTimeouts(logger as Logger) as Boolean {
    var b = T.fresh(21, 1, 2);
    b.apply("point", "B");
    b.apply("point", "B");
    b.apply("undo", null);
    T.expect(T.at(b.snapshot(), "b"), 1);
    T.expect(T.at(b.snapshot(), "srv"), "B");
    b.apply("undo", null);
    T.expect(T.at(b.snapshot(), "b"), 0);
    T.expect(T.at(b.snapshot(), "srv"), "A");
    T.expect(T.at(b.apply("undo", null), "error"), "nothing_to_undo");

    T.expect(T.at(b.apply("timeout", "A"), "ok"), true);
    T.expect(T.at(b.snapshot(), "ta"), 1);
    T.expect(T.at(b.snapshot(), "tl") != null, true);  // countdown runs
    T.expect(T.at(b.apply("timeout", "A"), "error"), "no timeouts left");
    b.apply("point", "A");                           // a point ends it
    T.expect(T.at(b.snapshot(), "tl"), null);
    b.apply("new_match", null);
    T.expect(T.at(b.snapshot(), "ta"), 0);
    T.expect(T.at(b.snapshot(), "a"), 0);
    return true;
}

(:test)
function localSwitchIntervalAndFirstServer(logger as Logger) as Boolean {
    var b = T.freshWith(21, 1, 2, 4, "B");
    T.expect(T.at(b.snapshot(), "srv"), "B");      // B serves first
    T.expect(b.state[L_PB], 1);
    T.scoreTimes(b, "A", 3);
    T.expect(T.at(b.snapshot(), "sw"), false);
    b.apply("point", "A");                    // total 4: switch every 4
    T.expect(T.at(b.snapshot(), "sw"), true);
    var never = T.freshWith(21, 1, 2, 0, "A");
    T.scoreTimes(never, "A", 14);
    T.expect(T.at(never.snapshot(), "sw"), false);  // 0 = no side switches
    // "At 6": once per set, on the point that first brings a team to 6.
    var at = T.freshWith(11, 1, 2, 106, "A");
    T.scoreTimes(at, "B", 5);
    T.scoreTimes(at, "A", 5);
    T.expect(T.at(at.snapshot(), "sw"), false);     // 5-5
    var left = T.at(at.snapshot(), "left") as String;
    at.apply("point", "A");                     // 6-5
    T.expect(T.at(at.snapshot(), "sw"), true);
    T.expect(T.at(at.snapshot(), "left"), left.equals("A") ? "B" : "A");  // sides swapped
    at.apply("point", "B");                     // 6-6: B reaches 6 second, no switch
    T.expect(T.at(at.snapshot(), "sw"), false);
    at.apply("undo", null);
    at.apply("undo", null);                     // back to 5-5: the switch is undone too
    T.expect(T.at(at.snapshot(), "left"), left);
    return true;
}

(:test)
function localSettingsApplyBeforeTheFirstPoint(logger as Logger) as Boolean {
    var b = T.freshWith(21, 1, 2, -1, "A");
    b.configure(15, 3, 2, -1, "B");            // nothing played yet: at once
    T.expect(T.at(b.snapshot(), "to"), 15);
    T.expect(T.at(b.snapshot(), "srv"), "B");
    b.apply("point", "A");
    b.configure(11, 1, 2, -1, "A");            // match running: winning points apply at once, other settings next match
    T.expect(T.at(b.snapshot(), "to"), 11);
    T.expect(b.state[L_BESTOF], 3);
    T.expect(b.state[L_FIRST], 2);
    T.expect(T.at(b.snapshot(), "a"), 1);
    b.apply("new_match", null);
    T.expect(T.at(b.snapshot(), "to"), 11);
    T.expect(b.state[L_BESTOF], 1);
    T.expect(T.at(b.snapshot(), "srv"), "A");
    T.expect(T.at(b.snapshot(), "el") != null, true);  // the match clock runs
    return true;
}

(:test)
function localChangeWinningPointsMidMatch(logger as Logger) as Boolean {
    // 1. Increase 15 -> 21 while at set/match point (14-12).
    var b = T.fresh(15, 1, 2);
    T.scoreTimes(b, "A", 14);
    T.scoreTimes(b, "B", 12);
    T.expect(T.at(b.snapshot(), "sp"), "A");
    T.expect(T.at(b.snapshot(), "mp"), "A");
    b.configure(21, 1, 2, -1, "A");
    T.expect(T.at(b.snapshot(), "to"), 21);
    T.expect(T.at(b.snapshot(), "sp"), null);
    T.expect(T.at(b.snapshot(), "mp"), null);
    b.apply("point", "A");  // 15-12: continues instead of winning
    T.expect(T.at(b.snapshot(), "a"), 15);
    T.expect(T.at(b.snapshot(), "win"), null);
    T.expect(T.at(b.apply("undo", null), "ok"), true);
    T.expect(T.at(b.snapshot(), "a"), 14);
    T.expect(T.at(b.snapshot(), "to"), 21);
    T.expect(T.at(b.apply("undo", null), "error"), "nothing_to_undo");

    // 2. Lowering 21 -> 15 when already 16-12 is rejected for the current set.
    var c = T.fresh(21, 1, 2);
    T.scoreTimes(c, "A", 16);
    T.scoreTimes(c, "B", 12);
    c.configure(15, 1, 2, -1, "A");
    T.expect(T.at(c.snapshot(), "to"), 21);  // stays 21 until new_match
    c.apply("new_match", null);
    T.expect(T.at(c.snapshot(), "to"), 15);

    // 3. Best of 3 deciding set stays at 15 when configure() does not change points.
    var d = T.fresh(21, 3, 2);
    T.scoreTimes(d, "A", 21);  // A wins set 1
    T.scoreTimes(d, "B", 21);  // B wins set 2
    d.apply("point", "A");     // starts set 3 (deciding set to 15)
    T.expect(T.at(d.snapshot(), "set"), 3);
    T.expect(T.at(d.snapshot(), "to"), 15);
    d.configure(21, 3, 2, -1, "A");
    T.expect(T.at(d.snapshot(), "to"), 15);
    T.expect(T.at(d.apply("undo", null), "ok"), true);
    T.expect(T.at(d.snapshot(), "a"), 0);

    // 4. ... nor when it does: the match's points change, the deciding set stays at 15.
    d.apply("point", "A");
    d.configure(11, 3, 2, -1, "A");
    T.expect(T.at(d.snapshot(), "to"), 15);
    T.expect(d.state[L_POINTS], 11);
    return true;
}

(:test)
function localChangeSideSwitchesMidMatch(logger as Logger) as Boolean {
    var b = T.fresh(21, 1, 2);
    T.scoreTimes(b, "A", 3);
    b.configure(21, 1, 2, 4, "A");             // every 4: at once
    b.apply("point", "A");                     // total 4
    T.expect(T.at(b.snapshot(), "sw"), true);
    b.apply("undo", null);
    b.apply("point", "B");                     // undo replays with the new interval
    T.expect(T.at(b.snapshot(), "sw"), true);
    b.configure(21, 1, 2, 0, "A");             // never
    T.scoreTimes(b, "A", 4);
    T.expect(T.at(b.snapshot(), "sw"), false);
    T.expect(T.at(b.snapshot(), "a"), 7);
    return true;
}

(:test)
function localBreakTimer(logger as Logger) as Boolean {
    var b = T.fresh(21, 1, 2);
    T.expect(T.at(b.snapshot(), "bt"), null);
    T.expect(T.at(b.startBreak(5), "ok"), false);   // 10 s .. 10 min
    T.expect(T.at(b.startBreak(601), "ok"), false);
    T.expect(T.at(b.startBreak(180), "ok"), true);
    var bt = T.at(b.snapshot(), "bt") as Number;
    T.expect(bt >= 179 && bt <= 180, true);
    b.apply("stop_timer", null);
    T.expect(T.at(b.snapshot(), "bt"), null);
    b.startBreak(120);
    b.apply("point", "A");                           // a point ends it
    T.expect(T.at(b.snapshot(), "bt"), null);
    b.startBreak(120);
    b.apply("timeout", null);                        // a timeout replaces it
    T.expect(T.at(b.snapshot(), "bt"), null);
    T.expect(T.at(b.snapshot(), "tl") != null, true);
    b.startBreak(120);                               // and a break replaces a timeout
    T.expect(T.at(b.snapshot(), "tl"), null);
    return true;
}

(:test)
function localUndoReplaysEveryStepOfALongMatch(logger as Logger) as Boolean {
    var b = T.fresh(21, 3, 2);
    var seen = [] as Array<String>;
    var pattern = ["A", "B", "B", "A", "A", "A", "B"];
    var n = 0;
    while (T.at(b.snapshot(), "win") == null && n < 400) {
        seen.add(T.key(b));
        if (n % 37 == 5 && b.state[L_OVER] == 0) {
            b.apply("timeout", n % 2 == 0 ? "A" : "B");  // counted timeouts are undo steps too
        } else {
            var t = pattern[n % pattern.size()] as String;
            if ((T.at(b.snapshot(), "set") as Number) == 2) {  // B wins set 2: three sets
                t = t.equals("A") ? "B" : "A";
            }
            b.apply("point", t);
        }
        n++;
    }
    T.expect(T.at(b.snapshot(), "win") != null, true);
    T.expect(b.eventCount() > 100, true);  // three sets
    // Undo every step: each earlier position comes back exactly.
    for (var i = seen.size() - 1; i >= 0; i--) {
        if (T.isTrue(T.at(b.apply("undo", null), "ok"))) {
            T.expect(T.key(b), seen[i]);
        }
    }
    T.expect(T.at(b.snapshot(), "a"), 0);
    T.expect(T.at(b.snapshot(), "set"), 1);
    T.expect(T.at(b.apply("undo", null), "error"), "nothing_to_undo");
    return true;
}

(:test)
function localServeAtStartAndBetweenSets(logger as Logger) as Boolean {
    var b = T.fresh(21, 3, 2);
    T.expect(T.at(b.apply("serve", "B"), "ok"), true);  // at 0-0
    T.expect(T.at(b.snapshot(), "srv"), "B");
    T.scoreTimes(b, "A", 21);                           // A wins set 1
    T.expect(b.state[L_OVER], 1);
    T.expect(T.at(b.snapshot(), "srv"), "A");                // default: A received first in set 1
    T.expect(T.at(b.apply("serve", "B"), "ok"), true);  // they choose B: set 2 starts now
    T.expect(T.at(b.snapshot(), "set"), 2);
    T.expect(b.state[L_OVER], 0);
    T.expect(T.at(b.snapshot(), "a"), 0);
    T.expect(T.at(b.snapshot(), "srv"), "B");
    T.expect(T.at(b.snapshot(), "p"), 1);
    b.apply("point", "A");
    T.expect(T.at(b.apply("serve", "B"), "ok"), false);  // not after the first point
    b.apply("undo", null);
    b.apply("undo", null);                              // the choice is an undo step
    T.expect(T.at(b.snapshot(), "set"), 1);
    T.expect(b.state[L_OVER], 1);
    return true;
}

(:test)
function localServeChosenAtNewMatchIsSetup(logger as Logger) as Boolean {
    var b = T.fresh(21, 1, 2);
    T.expect(T.at(b.apply("serve", "B"), "ok"), true);    // "New match" -> They serve
    T.expect(b.eventCount(), 0);                          // not an undo step
    T.expect(b.notStarted(), true);
    T.expect(T.at(b.apply("undo", null), "error"), "nothing_to_undo");
    b.configure(15, 1, 2, -1, "A");                       // settings at 0-0 apply at once ...
    T.expect(T.at(b.snapshot(), "to"), 15);
    T.expect(T.at(b.snapshot(), "srv"), "B");                  // ... and keep the chosen server
    b.configure(15, 1, 2, -1, "B");                       // the first-serve setting itself changed
    T.expect(T.at(b.snapshot(), "srv"), "B");
    b.configure(15, 1, 2, -1, "A");
    T.expect(T.at(b.snapshot(), "srv"), "A");
    b.apply("point", "A");
    b.apply("undo", null);                                // back to 0-0 with the setup kept
    T.expect(T.at(b.snapshot(), "to"), 15);
    T.expect(T.at(b.snapshot(), "srv"), "A");
    return true;
}

(:test)
function localSaveReloadAndOldFormat(logger as Logger) as Boolean {
    var b = T.fresh(21, 1, 2);
    T.scoreTimes(b, "A", 3);
    b.apply("point", "B");
    b.save();
    var r = new LocalBoard(21, 1, 2, -1, "A");            // the app starts again
    T.expect(T.key(r), T.key(b));
    T.expect(r.eventCount(), 4);
    r.apply("undo", null);                                // the undo list was saved too
    T.expect(T.at(r.snapshot(), "a"), 3);
    T.expect(T.at(r.snapshot(), "b"), 0);
    // A match saved by 1.10.0 or earlier (dictionaries) is dropped: 0-0.
    Application.Storage.setValue("local", {"a" => 5, "b" => 3, "to" => 21, "t0" => 1});
    Application.Storage.setValue("localBase", {"a" => 0});
    Application.Storage.setValue("localEv", [1, 1, 2]);
    var old = new LocalBoard(21, 1, 2, -1, "A");
    T.expect(T.at(old.snapshot(), "a"), 0);
    T.expect(old.eventCount(), 0);
    old.apply("point", "A");
    T.expect(T.at(old.snapshot(), "a"), 1);
    Application.Storage.deleteValue("local");
    Application.Storage.deleteValue("localBase");
    Application.Storage.deleteValue("localEv");
    return true;
}

(:test)
function localUndoListFoldsAfter400Steps(logger as Logger) as Boolean {
    var b = T.fresh(21, 1, 2);
    var seen = [] as Array<String>;
    for (var i = 0; i < 410; i++) {
        seen.add(T.key(b));
        b.apply("point", i % 2 == 0 ? "A" : "B");  // never two ahead: the set goes on
    }
    T.expect(b.eventCount(), 400);                        // the oldest 10 are in the base
    for (var i = 409; i >= 404; i--) {
        b.apply("undo", null);
        T.expect(T.key(b), seen[i]);
    }
    return true;
}

(:test)
function localSameSettingsChangeNothing(logger as Logger) as Boolean {
    var b = T.fresh(21, 1, 2);
    b.startBreak(120);
    b.configure(21, 1, 2, -1, "A");                       // another setting changed (My team, Vibrate ...)
    T.expect(T.at(b.snapshot(), "bt") != null, true);     // the break at 0-0 keeps running
    T.scoreTimes(b, "A", 16);
    T.scoreTimes(b, "B", 12);
    b.configure(15, 1, 2, -1, "A");                       // 16-12: not for this set
    T.expect(T.at(b.snapshot(), "to"), 21);
    b.configure(21, 1, 2, -1, "A");                       // and back: the undo list stays
    T.expect(b.eventCount(), 28);
    T.expect(T.at(b.apply("undo", null), "ok"), true);
    T.expect(T.at(b.snapshot(), "b"), 11);
    return true;
}
