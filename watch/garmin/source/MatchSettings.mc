// SPDX-License-Identifier: MIT
//
// "Match settings" in the watch menu: points to win, sets, side switches,
// players per team (who serves first is asked by "New match" and after each set). With a board they change the board's match
// (watch protocol "settings", like the voice "play to fifteen"); without one,
// the watch's own "Without board" settings (as in the phone app).

import Toybox.Lang;
import Toybox.WatchUi;

module MatchSettings {
    //! Setting keys and their choices (values as BoardClient.changeSetting takes them).
    function choices(key as Symbol) as Array<Number> {
        switch (key) {
            case :points: return [21, 15, 11, 25];
            case :sets: return [1, 3];
            case :switch: return [-1, 5, 7, 106, 108, 111, 0];  // 100 + N: once, at N
            case :players: return [2, 3, 4, 1];
            default: return [0, 1];  // :first: 0 = my team, 1 = the other team
        }
    }

    function title(key as Symbol) as String {
        switch (key) {
            case :points: return Tr.t("Points to win");
            case :sets: return Tr.t("Sets");
            case :switch: return Tr.t("Switch sides");
            case :players: return Tr.t("Players per team");
            default: return Tr.t("First serve");
        }
    }

    function label(key as Symbol, value as Number?) as String {
        if (value == null) {
            return "-";
        }
        var v = value as Number;
        switch (key) {
            case :points: return Tr.f("{} points", v);
            case :sets: return v == 1 ? Tr.t("One set") : Tr.f("Best of {}", v);
            case :switch: return v < 0 ? Tr.t("Standard 7 / 5") : (v == 0 ? Tr.t("Never") :
                                 (v >= 100 ? Tr.f("At {}", v - 100) : Tr.f("Every {}", v)));
            case :players: return v <= 1 ? Tr.t("1 (no numbers)") : v.toString();
            default: return v == 0 ? Tr.t("Us") : Tr.t("Them");
        }
    }

    function menu(client as BoardClient) as WatchUi.Menu2 {
        var m = new WatchUi.Menu2({:title => menuTitle(Tr.t("Match"))});
        var keys = [:points, :sets, :switch, :players];  // first serve: asked by New match
        for (var i = 0; i < keys.size(); i++) {
            var k = keys[i];
            m.addItem(new WatchUi.MenuItem(title(k), label(k, client.currentSetting(k)), k, null));
        }
        return m;
    }
}

class MatchSettingsDelegate extends WatchUi.Menu2InputDelegate {
    private var _client as BoardClient;

    function initialize(client as BoardClient) {
        Menu2InputDelegate.initialize();
        _client = client;
    }

    function onSelect(item as WatchUi.MenuItem) as Void {
        var key = item.getId() as Symbol;
        var list = new WatchUi.Menu2({:title => menuTitle(MatchSettings.title(key))});
        var values = MatchSettings.choices(key);
        for (var i = 0; i < values.size(); i++) {
            list.addItem(new WatchUi.MenuItem(MatchSettings.label(key, values[i]), null, values[i], null));
        }
        WatchUi.pushView(list, new SettingChoiceDelegate(_client, key, item), WatchUi.SLIDE_LEFT);
    }
}

class SettingChoiceDelegate extends WatchUi.Menu2InputDelegate {
    private var _client as BoardClient;
    private var _key as Symbol;
    private var _parent as WatchUi.MenuItem;

    function initialize(client as BoardClient, key as Symbol, parent as WatchUi.MenuItem) {
        Menu2InputDelegate.initialize();
        _client = client;
        _key = key;
        _parent = parent;
    }

    function onSelect(item as WatchUi.MenuItem) as Void {
        var value = item.getId() as Number;
        _client.changeSetting(_key, value);
        _parent.setSubLabel(MatchSettings.label(_key, value));
        WatchUi.popView(WatchUi.SLIDE_RIGHT);
    }
}
