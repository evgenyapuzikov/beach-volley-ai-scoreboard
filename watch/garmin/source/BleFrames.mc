// SPDX-License-Identifier: MIT
//
// Bluetooth LE watch link: the 20-byte frames of docs/watch_ble.md, encoded
// and decoded here (the board's side: admin_core/watch_ble.hpp). Intents are
// the watch protocol's messages; the State frame decodes to the same compact
// state "s" as a /watch reply, so the rest of the app does not care which
// transport is used.

import Toybox.Lang;

module BleFrames {
    const SERVICE = "c4365b71-24b5-488d-a8cb-335703b9f34a";
    const INTENT = "c4365b72-24b5-488d-a8cb-335703b9f34a";
    const STATE = "c4365b73-24b5-488d-a8cb-335703b9f34a";
    const INFO = "c4365b74-24b5-488d-a8cb-335703b9f34a";
    const COMPANY = 0xFFFF;  // manufacturer data: one flag byte, bit 0 = pairing open

    const OP_HELLO = 0x01;
    const OP_PAIR = 0x02;
    const OP_SYNC = 0x10;
    const HELLO_ACK = 0xFFFF;  // echoed once in HELLO/PAIR reply ack so broadcast State is not mistaken for it

    const RESULT_OK = 0;
    const RESULT_DUP = 1;
    const RESULT_ERROR = 2;
    const ERROR_NOT_PAIRED = 5;
    const ERROR_PAIRING_CLOSED = 7;

    //! "BR-0482".
    function boardName(code as Number) as String {
        return "BR-" + (code % 10000).format("%04d");
    }

    //! 16-bit seq on the air (1..65535, then 1 again) for the app's seq.
    function seq16(seq as Number) as Number {
        return ((seq - 1) % 65535) + 1;
    }

    //! Intents in op order: 0x10 sync .. 0x19 next_game.
    const OPS = ["sync", "point", "undo", "timeout", "end_timeout", "timer", "stop_timer", "new_match",
                 "settings", "next_game"];

    function opFor(what as String) as Number {
        for (var i = 0; i < OPS.size(); i++) {
            if (what.equals(OPS[i])) {
                return 0x10 + i;
            }
        }
        return 0x10;
    }

    //! A watch protocol message ({"do", "seq", "team", ...}) as an Intent frame.
    function encodeIntent(msg as Dictionary) as ByteArray {
        var what = msg["do"] as String;
        var op = opFor(what);
        var seq = msg["seq"] instanceof Number ? seq16(msg["seq"] as Number) : 0;
        var team = msg["team"];
        var t = team instanceof String ? (team.equals("A") ? 1 : 2) : 0;
        var out = [op, seq & 0xFF, (seq >> 8) & 0xFF, t]b;
        if (op == 0x15) {
            var s = msg["seconds"] instanceof Number ? msg["seconds"] as Number : 0;
            out.addAll([s & 0xFF, (s >> 8) & 0xFF]b);
        } else if (op == 0x18) {
            var win = msg["win_points"];
            var best = msg["best_of_sets"];
            var sw = msg["side_switch_interval"];
            var at = msg["side_switch_at"];
            var swByte = 0xFE;
            if (at instanceof Number) {
                swByte = 0x80 | (at as Number);  // once per set, at this team score
            } else if (sw instanceof Number) {
                swByte = (sw as Number) < 0 ? 0xFF : (sw as Number);  // -1 = standard (7/5)
            }
            var players = msg["players_per_team"];
            out.addAll([win instanceof Number ? win : 0, best instanceof Number ? best : 0,
                        swByte, players instanceof Number ? players : 0xFF]b);
        }
        return out;
    }

    //! HELLO (pair false) or PAIR with this watch's 8-byte id.
    function encodeHello(pair as Boolean, id as ByteArray) as ByteArray {
        var out = [pair ? OP_PAIR : OP_HELLO, HELLO_ACK & 0xFF, (HELLO_ACK >> 8) & 0xFF, 1]b;
        out.addAll(id);
        return out;
    }

    function u16(b as ByteArray, at as Number) as Number {
        return b[at] | (b[at + 1] << 8);
    }

    function teamOf(bit as Number) as String {
        return bit == 0 ? "A" : "B";
    }

    function teams(bits as Number) as String? {
        var t = ((bits & 1) != 0 ? "A" : "") + ((bits & 2) != 0 ? "B" : "");
        return t.length() > 0 ? t : null;
    }

    //! The State frame as {"s" => compact state, "ack", "result", "error", "counter"}.
    //! Team names and the tournament fields come from Info ("na", "nb";
    //! `tour`: "tg", "tq", "tp" or null).
    function decodeState(b as ByteArray, na as String, nb as String, tour as Dictionary?) as Dictionary? {
        if (b.size() < 20 || b[0] != 0x01) {
            return null;
        }
        var f4 = b[4];
        var f6 = b[6];
        var f7 = b[7];
        var bo = (f4 >> 3) & 3;
        var win = (f6 >> 6) & 3;
        var tl = b[9];
        var bt = u16(b, 10);
        var el = u16(b, 12);
        var s = {
            "a" => b[1], "b" => b[2], "sa" => b[3] >> 4, "sb" => b[3] & 0x0F,
            "set" => f4 & 7, "bo" => bo == 2 ? 5 : (bo == 1 ? 3 : 1),
            "srv" => teamOf((f4 >> 5) & 1), "left" => teamOf((f4 >> 6) & 1), "sw" => (f4 & 0x80) != 0,
            "to" => b[5], "p" => f6 & 7, "pp" => (f6 >> 3) & 7, "win" => win == 0 ? null : teamOf(win - 1),
            "sp" => teams(f7 & 3), "mp" => teams((f7 >> 2) & 3), "ta" => (f7 >> 4) & 3, "tb" => (f7 >> 6) & 3,
            "si" => b[8] == 255 ? -1 : (b[8] >= 128 ? 0 : b[8]), "sat" => b[8] >= 128 && b[8] != 255 ? b[8] - 128 : 0,
            "tl" => tl == 0 ? null : tl, "bt" => bt == 0 ? null : bt,
            "el" => el == 0xFFFF ? null : el, "na" => na, "nb" => nb,
            "tg" => tour != null ? tour["tg"] : null, "tq" => tour != null ? tour["tq"] : null,
            "tp" => tour != null ? tour["tp"] : null
        };
        return {"s" => s, "ack" => u16(b, 14), "result" => b[16], "error" => b[17], "counter" => u16(b, 18)};
    }

    //! The Info frame as {"code", "pairing", "paired", "na", "nb", "tour"}
    //! ("tour": {"tg", "tq", "tp"} during a tournament, else null).
    function decodeInfo(b as ByteArray) as Dictionary? {
        if (b.size() < 20) {
            return null;
        }
        var tour = null;
        var from = 4;
        if ((b[3] & 4) != 0) {
            tour = {"tg" => b[4].toString() + "/" + b[5].toString(), "tq" => (b[3] & 8) != 0,
                    "tp" => (b[6] >> 4).toString() + (b[6] & 0x0F).toString() + "|" +
                            (b[7] >> 4).toString() + (b[7] & 0x0F).toString()};
            from = 8;
        }
        var names = ["", ""];
        var which = 0;
        for (var i = from; i < 20; i++) {
            if (b[i] == 0) {
                which += 1;
                if (which > 1) {
                    break;
                }
            } else {
                names[which] = (names[which] as String) + (b[i] as Number).toChar().toString();
            }
        }
        return {"code" => u16(b, 1), "pairing" => (b[3] & 1) != 0, "paired" => (b[3] & 2) != 0,
                "na" => names[0], "nb" => names[1], "tour" => tour};
    }

    //! The /watch "error" text for a State frame error code.
    function errorText(code as Number) as String {
        switch (code) {
            case 1: return "match_over";
            case 2: return "nothing_to_undo";
            case 3: return "no timeouts left";
            case 5: return "not paired";
            case 6: return "bad frame";
            case 7: return "pairing closed";
            case 8: return "too many watches";
            default: return "not possible now";
        }
    }
}
