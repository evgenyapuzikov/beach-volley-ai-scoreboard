// SPDX-License-Identifier: MIT
//
// Bluetooth frames against the same bytes as the board's tests
// (tests/admin_core/test_watch_ble.cpp).

import Toybox.Lang;
import Toybox.Test;

(:test)
function bleEncodesIntents(logger as Logger) as Boolean {
    T.expect(T.hex(BleFrames.encodeIntent({"do" => "point", "seq" => 0x012A, "team" => "B"})), T.hex([0x11, 0x2A, 0x01, 2]b));
    T.expect(T.hex(BleFrames.encodeIntent({"do" => "timer", "seq" => 5, "seconds" => 180})), T.hex([0x15, 5, 0, 0, 0xB4, 0]b));
    T.expect(T.hex(BleFrames.encodeIntent({"do" => "settings", "seq" => 6, "team" => "A", "win_points" => 15,
                                     "side_switch_interval" => 5})), T.hex([0x18, 6, 0, 1, 15, 0, 5, 0xFF]b));
    T.expect(T.hex(BleFrames.encodeIntent({"do" => "settings", "seq" => 6, "side_switch_interval" => -1})),
             T.hex([0x18, 6, 0, 0, 0, 0, 0xFF, 0xFF]b));
    T.expect(T.hex(BleFrames.encodeIntent({"do" => "sync"})), T.hex([0x10, 0, 0, 0]b));
    T.expect(T.hex(BleFrames.encodeIntent({"do" => "next_game", "seq" => 9})), T.hex([0x19, 9, 0, 0]b));
    T.expect(T.hex(BleFrames.encodeHello(true, [1, 2, 3, 4, 5, 6, 7, 8]b)),
             T.hex([2, 0xFF, 0xFF, 1, 1, 2, 3, 4, 5, 6, 7, 8]b));
    T.expect(BleFrames.seq16(65535), 65535);
    T.expect(BleFrames.seq16(65536), 1);  // wraps, as the board expects
    T.expect(BleFrames.boardName(482), "BR-0482");
    return true;
}

(:test)
function bleDecodesStateAndInfo(logger as Logger) as Boolean {
    // The board's EncodesTheStateFrame case: 20-18, sets 1-0, set 2, best of 3,
    // B serves and is left, switch due, to 21, player 2 of 2, set + match
    // point A, A took 1 timeout, standard switches, timeout 25 s, el 1312,
    // ack 0x1234, ok, counter 7.
    var f = [0x01, 20, 18, 0x10, 2 | (1 << 3) | (1 << 5) | (1 << 6) | 0x80, 21, 2 | (2 << 3), 1 | (1 << 2) | (1 << 4),
             255, 25, 0, 0, 0x20, 0x05, 0x34, 0x12, 0, 0, 7, 0]b;
    var d = BleFrames.decodeState(f, "Sharks", "Gulls", null) as Dictionary;
    var s = d["s"] as Dictionary;
    T.expect(T.at(s, "a"), 20);
    T.expect(T.at(s, "b"), 18);
    T.expect(T.at(s, "sa"), 1);
    T.expect(T.at(s, "set"), 2);
    T.expect(T.at(s, "bo"), 3);
    T.expect(T.at(s, "srv"), "B");
    T.expect(T.at(s, "left"), "B");
    T.expect(T.at(s, "sw"), true);
    T.expect(T.at(s, "p"), 2);
    T.expect(T.at(s, "pp"), 2);
    T.expect(T.at(s, "win"), null);
    T.expect(T.at(s, "sp"), "A");
    T.expect(T.at(s, "mp"), "A");
    T.expect(T.at(s, "ta"), 1);
    T.expect(T.at(s, "si"), -1);
    T.expect(T.at(s, "sat"), 0);
    T.expect(T.at(s, "tl"), 25);
    T.expect(T.at(s, "bt"), null);
    T.expect(T.at(s, "el"), 1312);
    T.expect(T.at(s, "na"), "Sharks");
    T.expect(T.at(d, "ack"), 0x1234);
    T.expect(T.at(d, "counter"), 7);
    T.expect(BleFrames.decodeState([0x02]b, "", "", null), null);
    var info = BleFrames.decodeInfo([1, 0xD5, 0x12, 1, 'S', 'h', 'a', 'r', 'k', 's', ' ', 0, 'G', 'u', 'l', 'l', 's', 0, 0, 0]b) as Dictionary;
    T.expect(T.at(info, "code"), 4821);
    T.expect(T.at(info, "pairing"), true);
    T.expect(T.at(info, "paired"), false);
    T.expect(T.at(info, "na"), "Sharks ");
    T.expect(T.at(info, "nb"), "Gulls");
    T.expect(BleFrames.errorText(5), "not paired");
    return true;
}

(:test)
function bleDecodesTournamentInfo(logger as Logger) as Boolean {
    // The board's TournamentInfoAndNextGame case: paired, tournament, waiting,
    // game 7 of 15, players 1+3 v 2+5, names cut to 5.
    var info = BleFrames.decodeInfo([1, 0xD5, 0x12, 2 | 4 | 8, 7, 15, 0x13, 0x25, 'I', 'r', 'i', 'k', '+', 0,
                                     'M', 'i', 's', 'h', 'a', 0]b) as Dictionary;
    T.expect(T.at(info, "na"), "Irik+");
    T.expect(T.at(info, "nb"), "Misha");
    var tour = info["tour"] as Dictionary;
    T.expect(T.at(tour, "tg"), "7/15");
    T.expect(T.at(tour, "tq"), true);
    T.expect(T.at(tour, "tp"), "13|25");
    var plain = BleFrames.decodeInfo([1, 0, 0, 2, 'A', 0, 'B', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]b) as Dictionary;
    T.expect(plain["tour"] as Dictionary?, null);
    return true;
}

(:test)
function bleSwitchOnceAtATeamScore(logger as Logger) as Boolean {
    // Settings intent "At 11": byte 6 = 0x80 | 11; the state's byte 8 the same way.
    T.expect(T.hex(BleFrames.encodeIntent({"do" => "settings", "seq" => 3, "side_switch_at" => 11})),
             T.hex([0x18, 3, 0, 0, 0, 0, 0x8B, 0xFF]b));
    var f = [0x01, 6, 5, 0, 1, 11, 0, 0, 0x8B, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]b;
    var s = (BleFrames.decodeState(f, "A", "B", null) as Dictionary)["s"] as Dictionary;
    T.expect(T.at(s, "sat"), 11);
    T.expect(T.at(s, "si"), 0);
    return true;
}
