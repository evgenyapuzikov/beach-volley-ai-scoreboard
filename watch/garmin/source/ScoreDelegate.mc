// SPDX-License-Identifier: MIT
//
// Buttons (Instinct, fenix):
//   UP    +1 them        DOWN  +1 us
//   START sync; after the match: new match (asks who serves; BACK: no)
//   BACK  undo (asks "UNDO?": START yes, BACK no)
// Touch watches with two buttons (Venu 4 / X1):
//   tap left half +1 us  tap right half +1 them (as the scores are drawn)
//   long-press the screen (or the system's menu hold): menu
//   swipes do nothing (a brushed screen must not score); START as above, BACK undo
//   hold UP: menu; the tree is in README.md ("Menu"): timeouts, break timer, new match,
//            match settings, setup (mode, find board, my team, tournament player #, GPS,
//            debug log, diagnostics), recording (pause / resume, save & exit, discard & exit)

import Toybox.Application;
import Toybox.Graphics;
import Toybox.Lang;
import Toybox.System;
import Toybox.WatchUi;

class ScoreDelegate extends WatchUi.BehaviorDelegate {
    const TAP_GAP_MS = 500;  // a second tap sooner than this is ignored (double tap, sweat)

    private var _client as BoardClient;
    private var _recorder as Recorder;
    private var _touch as Boolean;
    private var _lastTapMs as Number = 0;

    function initialize(client as BoardClient, recorder as Recorder) {
        BehaviorDelegate.initialize();
        _client = client;
        _recorder = recorder;
        var ds = System.getDeviceSettings();
        _touch = ds.isTouchScreen && (ds has :inputButtons) &&
                 (ds.inputButtons & System.BUTTON_INPUT_UP) == 0;  // no UP / DOWN buttons
    }

    function onPreviousPage() as Boolean {  // UP: them (on touch watches: a swipe, ignored)
        if (!_touch) {
            _client.point(other(_client.myTeam()));
        }
        return true;
    }

    function onNextPage() as Boolean {  // DOWN: us (on touch watches: a swipe, ignored)
        if (!_touch) {
            _client.point(_client.myTeam());
        }
        return true;
    }

    //! Touch watches: tap the score of the team that won the rally.
    function onTap(evt as WatchUi.ClickEvent) as Boolean {
        if (!_touch) {
            return false;  // falls through to onSelect (START)
        }
        var now = System.getTimer();
        if (now - _lastTapMs < TAP_GAP_MS) {
            return true;
        }
        _lastTapMs = now;
        var x = evt.getCoordinates()[0];
        var us = _client.myTeam();
        _client.point(x < System.getDeviceSettings().screenWidth / 2 ? us : other(us));
        return true;
    }

    //! Touch watches: long-press anywhere opens the menu.
    function onHold(evt as WatchUi.ClickEvent) as Boolean {
        if (!_touch) {
            return false;
        }
        return onMenu();
    }

    function onSelect() as Boolean {  // START
        if (_touch) {
            // A screen tap arrives here first, and reaches onTap (with its
            // position) only if this returns false. START: see onKey.
            return false;
        }
        start();
        return true;
    }

    //! START: the next tournament game while the board waits for it; a new
    //! match once this one is over (who serves? BACK: no); else sync.
    private function start() as Void {
        if (_client.tournamentWaiting()) {
            _client.nextGame();
        } else if (_client.matchOver()) {
            WatchUi.pushView(newMatchMenu(), new NewMatchServeDelegate(_client), WatchUi.SLIDE_UP);
        } else {
            _client.sync();
        }
    }

    //! Touch watches: the START button (taps do not send keys).
    function onKey(evt as WatchUi.KeyEvent) as Boolean {
        if (_touch && evt.getKey() == WatchUi.KEY_ENTER) {
            start();
            return true;
        }
        return false;
    }

    function onBack() as Boolean {  // BACK: undo, not exit (exit is in the menu)
        // Own question: START is yes (BACK then START undoes; the system
        // Confirmation would start on "No").
        WatchUi.pushView(new UndoView(), new UndoDelegate(_client), WatchUi.SLIDE_IMMEDIATE);
        return true;
    }

    //! Hold UP: only what applies now (the tree: README.md, "Menu"). After the
    //! match the likely next steps come first and the timeouts are gone.
    function onMenu() as Boolean {  // hold UP
        var menu = new WatchUi.Menu2({:title => "BeachRef"});
        var rec = _recorder.isActive();
        var over = _client.matchOver();
        var newMatch = new WatchUi.MenuItem("New match", "then: who serves", :newMatch, null);
        var exit = rec ? new WatchUi.MenuItem("Save & exit", "activity to Garmin Connect", :save, null)
                       : new WatchUi.MenuItem("Exit", null, :exit, null);
        if (over) {
            menu.addItem(newMatch);
            menu.addItem(exit);
        } else if (_client.timeoutLeft() != null) {
            menu.addItem(new WatchUi.MenuItem("End timeout", null, :endTimeout, null));
        } else {
            menu.addItem(new WatchUi.MenuItem("Timeout us", null, :timeoutUs, null));
            menu.addItem(new WatchUi.MenuItem("Timeout them", null, :timeoutThem, null));
        }
        if (_client.breakLeft() != null) {
            menu.addItem(new WatchUi.MenuItem("Stop break", null, :stopBreak, null));
        } else {
            menu.addItem(new WatchUi.MenuItem("Break timer", "1-10 min", :startBreak, null));
        }
        if (!over) {
            menu.addItem(newMatch);
        }
        menu.addItem(new WatchUi.MenuItem("Match settings", settingsWhere(), :settings, null));
        menu.addItem(new WatchUi.MenuItem("Setup", null, :setup, null));
        if (rec) {
            menu.addItem(new WatchUi.MenuItem(_recorder.isRecording() ? "Pause recording" : "Resume recording",
                                              null, :pause, null));
        }
        if (!over) {
            menu.addItem(exit);
        }
        if (rec) {
            menu.addItem(new WatchUi.MenuItem("Discard & exit", null, :discard, null));
        }
        WatchUi.pushView(menu, new MainMenuDelegate(_client, _recorder), WatchUi.SLIDE_UP);
        return true;
    }

    private function settingsWhere() as String {
        return _client.isLocal() ? "this watch" : "the board";
    }
}

//! "Setup": one-time choices, out of the way during play.
function setupMenu(client as BoardClient) as WatchUi.Menu2 {
    var menu = new WatchUi.Menu2({:title => "Setup"});
    menu.addItem(new WatchUi.MenuItem("Mode", modeLabel(client.mode()), :mode, null));
    if (client.mode() == BoardClient.MODE_BLE) {
        var code = client.boardCode();
        menu.addItem(new WatchUi.MenuItem("Find board", code >= 0 ? BleFrames.boardName(code) : "none yet", :findBoard, null));
    }
    menu.addItem(new WatchUi.MenuItem("My team", teamName(client, client.myTeam()), :myTeam, null));
    menu.addItem(new WatchUi.MenuItem("Tournament player #", tourPlayerLabel(), :tourPlayer, null));
    menu.addItem(new WatchUi.MenuItem("GPS", Recorder.gpsSetting() ? "On" : "Off", :gps, null));
    menu.addItem(new WatchUi.MenuItem("Debug log", Diag.enabled ? "On" : "Off", :debugLog, null));
    menu.addItem(new WatchUi.MenuItem("Diagnostics", Diag.memoryText(), :diag, null));
    return menu;
}

//! The "TourPlayer" setting (also in the phone app): 0 = none, 1..5.
function tourPlayerSetting() as Number {
    var p = Application.Properties.getValue("TourPlayer");
    return p instanceof Number && p >= 0 && p <= 5 ? p as Number : 0;
}

function tourPlayerLabel() as String {
    var p = tourPlayerSetting();
    return p == 0 ? "None" : "#" + p.toString();
}

function other(team as String) as String {
    return team.equals("A") ? "B" : "A";
}

//! The board's name for team "A" / "B", or "Team A" / "Team B" before the first reply.
function teamName(client as BoardClient, team as String) as String {
    var s = client.state;
    var n = s != null ? s[team.equals("A") ? "na" : "nb"] : null;
    return n instanceof String ? n : "Team " + team;
}

//! "UNDO?" (START: yes, BACK: no), drawn below the subscreen like "DISCARD?".
class UndoView extends WatchUi.View {
    function initialize() {
        View.initialize();
    }

    function onUpdate(dc as Graphics.Dc) as Void {
        dc.setColor(Graphics.COLOR_WHITE, Graphics.COLOR_BLACK);
        dc.clear();
        drawQuestion(dc, "UNDO?", "the last action", "START: yes", "BACK: no");
    }
}

class UndoDelegate extends WatchUi.BehaviorDelegate {
    private var _client as BoardClient;

    function initialize(client as BoardClient) {
        BehaviorDelegate.initialize();
        _client = client;
    }

    function onSelect() as Boolean {  // START (or a tap on touch watches)
        WatchUi.popView(WatchUi.SLIDE_IMMEDIATE);
        _client.undo();
        return true;
    }

    function onBack() as Boolean {
        WatchUi.popView(WatchUi.SLIDE_IMMEDIATE);
        return true;
    }
}

//! "New match": who serves first; choosing starts the match, BACK keeps the
//! old one (from START after a match, or the menu).
function newMatchMenu() as WatchUi.Menu2 {
    var menu = new WatchUi.Menu2({:title => "New match"});
    menu.addItem(new WatchUi.MenuItem("We serve", "same teams, 0-0", 0, null));
    menu.addItem(new WatchUi.MenuItem("They serve", "same teams, 0-0", 1, null));
    return menu;
}

class NewMatchServeDelegate extends WatchUi.Menu2InputDelegate {
    private var _client as BoardClient;

    function initialize(client as BoardClient) {
        Menu2InputDelegate.initialize();
        _client = client;
    }

    function onSelect(item as WatchUi.MenuItem) as Void {
        var us = _client.myTeam();
        _client.newMatch();
        _client.setServer((item.getId() as Number) == 0 ? us : other(us));
        WatchUi.popView(WatchUi.SLIDE_DOWN);
    }
}

//! "Discard activity?" (START: yes, BACK: no), drawn below the subscreen.
class DiscardView extends WatchUi.View {
    function initialize() {
        View.initialize();
    }

    function onUpdate(dc as Graphics.Dc) as Void {
        dc.setColor(Graphics.COLOR_WHITE, Graphics.COLOR_BLACK);
        dc.clear();
        drawQuestion(dc, "DISCARD?", "activity is lost", "START: yes", "BACK: no");
    }
}

class DiscardDelegate extends WatchUi.BehaviorDelegate {
    private var _recorder as Recorder;

    function initialize(recorder as Recorder) {
        BehaviorDelegate.initialize();
        _recorder = recorder;
    }

    function onSelect() as Boolean {
        _recorder.discard();
        System.exit();
    }

    function onBack() as Boolean {
        WatchUi.popView(WatchUi.SLIDE_IMMEDIATE);
        return true;
    }
}

class MainMenuDelegate extends WatchUi.Menu2InputDelegate {
    private var _client as BoardClient;
    private var _recorder as Recorder;

    function initialize(client as BoardClient, recorder as Recorder) {
        Menu2InputDelegate.initialize();
        _client = client;
        _recorder = recorder;
    }

    function onSelect(item as WatchUi.MenuItem) as Void {
        var id = item.getId();
        var us = _client.myTeam();
        if (id == :timeoutUs) {
            _client.timeout(us);
        } else if (id == :timeoutThem) {
            _client.timeout(other(us));
        } else if (id == :endTimeout) {
            _client.endTimeout();
        } else if (id == :stopBreak) {
            _client.stopBreak();
        } else if (id == :startBreak) {
            var list = new WatchUi.Menu2({:title => "Break"});
            for (var m = 1; m <= 10; m++) {
                list.addItem(new WatchUi.MenuItem(m.toString() + " min", null, m * 60, null));
            }
            WatchUi.switchToView(list, new BreakChoiceDelegate(_client), WatchUi.SLIDE_LEFT);
            return;
        } else if (id == :newMatch) {
            // Replace the menu by the serve choice, so BACK goes back to the score.
            WatchUi.switchToView(newMatchMenu(), new NewMatchServeDelegate(_client), WatchUi.SLIDE_LEFT);
            return;
        } else if (id == :setup) {
            WatchUi.switchToView(setupMenu(_client), new SetupDelegate(_client, _recorder), WatchUi.SLIDE_LEFT);
            return;
        } else if (id == :settings) {
            WatchUi.switchToView(MatchSettings.menu(_client), new MatchSettingsDelegate(_client), WatchUi.SLIDE_LEFT);
            return;
        } else if (id == :pause) {
            if (_recorder.isRecording()) {
                _recorder.pause();
            } else {
                _recorder.resume();
            }
        } else if (id == :save) {
            _recorder.save();
            System.exit();
        } else if (id == :discard) {
            WatchUi.switchToView(new DiscardView(), new DiscardDelegate(_recorder), WatchUi.SLIDE_IMMEDIATE);
            return;
        } else if (id == :exit) {
            System.exit();
        }
        WatchUi.popView(WatchUi.SLIDE_DOWN);
    }
}

//! "Break timer" minutes list: starts the break and goes back to the score.
class BreakChoiceDelegate extends WatchUi.Menu2InputDelegate {
    private var _client as BoardClient;

    function initialize(client as BoardClient) {
        Menu2InputDelegate.initialize();
        _client = client;
    }

    function onSelect(item as WatchUi.MenuItem) as Void {
        _client.startBreak(item.getId() as Number);
        WatchUi.popView(WatchUi.SLIDE_RIGHT);
    }
}

//! "Setup" items: toggles stay in the menu to show the change.
class SetupDelegate extends WatchUi.Menu2InputDelegate {
    private var _client as BoardClient;
    private var _recorder as Recorder;

    function initialize(client as BoardClient, recorder as Recorder) {
        Menu2InputDelegate.initialize();
        _client = client;
        _recorder = recorder;
    }

    function onSelect(item as WatchUi.MenuItem) as Void {
        var id = item.getId();
        if (id == :mode) {
            // Bluetooth -> web -> watch only -> Bluetooth (web needs a URL,
            // Bluetooth a watch that can use it).
            var next = (_client.mode() + 1) % 3;
            if (next == BoardClient.MODE_BLE && !BleLink.supported()) {
                next = BoardClient.MODE_WEB;
            }
            _client.setMode(next);
            item.setSubLabel(modeLabel(next));
        } else if (id == :findBoard) {
            WatchUi.switchToView(new SearchView(), new SearchDelegate(), WatchUi.SLIDE_LEFT);
            _client.findBoards(new FoundHandler(_client).method(:onFound));
            return;
        } else if (id == :myTeam) {
            var us = _client.myTeam();
            _client.setMyTeam(other(us));
            item.setSubLabel(teamName(_client, other(us)));
        } else if (id == :tourPlayer) {
            var list = new WatchUi.Menu2({:title => "Tournament #"});
            list.addItem(new WatchUi.MenuItem("None", "use My team", 0, null));
            for (var p = 1; p <= 5; p++) {
                list.addItem(new WatchUi.MenuItem("#" + p.toString(), null, p, null));
            }
            list.setFocus(tourPlayerSetting());
            WatchUi.pushView(list, new TourPlayerDelegate(item), WatchUi.SLIDE_LEFT);
            return;
        } else if (id == :gps) {
            var on = !Recorder.gpsSetting();
            _recorder.setGps(on);
            item.setSubLabel(on ? "On" : "Off");
        } else if (id == :debugLog) {
            Diag.setEnabled(!Diag.enabled);
            item.setSubLabel(Diag.enabled ? "On" : "Off");
        } else if (id == :diag) {
            WatchUi.switchToView(new DiagView(_client), new WatchUi.BehaviorDelegate(), WatchUi.SLIDE_LEFT);
            return;
        }
        WatchUi.requestUpdate();  // stay in the menu (Find board shows after reopening it)
    }
}

//! "Tournament player #": the wearer's number; "US" follows that player's
//! team game by game in a board's tournament (docs/tournament.md).
class TourPlayerDelegate extends WatchUi.Menu2InputDelegate {
    private var _parent as WatchUi.MenuItem;

    function initialize(parent as WatchUi.MenuItem) {
        Menu2InputDelegate.initialize();
        _parent = parent;
    }

    function onSelect(item as WatchUi.MenuItem) as Void {
        Application.Properties.setValue("TourPlayer", item.getId() as Number);
        _parent.setSubLabel(tourPlayerLabel());
        WatchUi.popView(WatchUi.SLIDE_RIGHT);
    }
}

//! A yes/no question below the subscreen (positions designed on 176x176,
//! scaled to the screen).
function drawQuestion(dc as Graphics.Dc, title as String, line as String, yes as String, no as String) as Void {
    var x = dc.getWidth() / 2;
    var h = dc.getHeight();
    var c = Graphics.TEXT_JUSTIFY_CENTER | Graphics.TEXT_JUSTIFY_VCENTER;
    dc.drawText(x, h * 84 / 176, Graphics.FONT_SMALL, title, c);
    dc.drawText(x, h * 110 / 176, Graphics.FONT_XTINY, line, c);
    dc.drawText(x, h * 140 / 176, Graphics.FONT_XTINY, yes, c);
    dc.drawText(x, h * 158 / 176, Graphics.FONT_XTINY, no, c);
}

//! "Us" / "Them": who serves first in the next set (asked after each set).
function firstServeMenu(title as String) as WatchUi.Menu2 {
    var menu = new WatchUi.Menu2({:title => title});
    menu.addItem(new WatchUi.MenuItem("Us", null, 0, null));
    menu.addItem(new WatchUi.MenuItem("Them", null, 1, null));
    return menu;
}

//! BACK keeps the default server (after a set: the team that received first).
class FirstServeDelegate extends WatchUi.Menu2InputDelegate {
    private var _client as BoardClient;

    function initialize(client as BoardClient) {
        Menu2InputDelegate.initialize();
        _client = client;
    }

    function onSelect(item as WatchUi.MenuItem) as Void {
        var us = _client.myTeam();
        _client.setServer((item.getId() as Number) == 0 ? us : other(us));
        WatchUi.popView(WatchUi.SLIDE_RIGHT);
    }
}

function modeLabel(m as Number) as String {
    return m == BoardClient.MODE_BLE ? "Bluetooth" : (m == BoardClient.MODE_WEB ? "Web (phone)" : "Watch only");
}

//! Find board: "SEARCHING" while the watch scans (8 s).
class SearchView extends WatchUi.View {
    function initialize() {
        View.initialize();
    }

    function onUpdate(dc as Graphics.Dc) as Void {
        dc.setColor(Graphics.COLOR_WHITE, Graphics.COLOR_BLACK);
        dc.clear();  // else the menu below shows through
        drawQuestion(dc, "SEARCHING", "boards nearby", "", "");
    }
}

class SearchDelegate extends WatchUi.BehaviorDelegate {
    function initialize() {
        BehaviorDelegate.initialize();
    }

    function onBack() as Boolean {
        return true;  // the list follows in a few seconds
    }
}

//! The boards found: pick one to pair with ("pairing" = its window is open).
class FoundHandler {
    private var _client as BoardClient;

    function initialize(client as BoardClient) {
        _client = client;
    }

    function onFound(found as Dictionary) as Void {
        var menu = new WatchUi.Menu2({:title => "Boards"});
        var names = found.keys();
        for (var i = 0; i < names.size(); i++) {
            var name = names[i] as String;
            menu.addItem(new WatchUi.MenuItem(name, found[name] == true ? "pairing open" : "say: pair watch", name, null));
        }
        if (names.size() == 0) {
            menu.addItem(new WatchUi.MenuItem("None found", "board on? in range?", :none, null));
        }
        WatchUi.switchToView(menu, new BoardChoiceDelegate(_client), WatchUi.SLIDE_LEFT);
    }
}

class BoardChoiceDelegate extends WatchUi.Menu2InputDelegate {
    private var _client as BoardClient;

    function initialize(client as BoardClient) {
        Menu2InputDelegate.initialize();
        _client = client;
    }

    function onSelect(item as WatchUi.MenuItem) as Void {
        var id = item.getId();
        if (id instanceof String && id.length() == 7) {  // "BR-4821"
            var code = id.substring(3, 7);
            if (code != null && code.toNumber() != null) {
                _client.chooseBoard(code.toNumber() as Number);
            }
        }
        WatchUi.popView(WatchUi.SLIDE_RIGHT);
    }
}
