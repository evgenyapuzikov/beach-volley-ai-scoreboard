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
//   Setup -> Controls: Buttons (setting "ButtonScoring"): START +1 us, BACK +1 them,
//   timed by the app: a long BACK opens the menu, a long START asks "UNDO?";
//   taps on the score do nothing (the menus still take touch). After the
//   match (or between tournament games) START and BACK work as above.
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
    const HOLD_MS = 600;     // Buttons mode: a press this long is a hold, not a point

    private var _client as BoardClient;
    private var _recorder as Recorder;
    private var _touch as Boolean;
    private var _lastTapMs as Number? = null;  // System.getTimer() wraps after ~24.8 days: compare differences only
    private var _pressKey as Number? = null;  // Buttons mode: the key held down (KEY_ENTER / KEY_ESC)
    private var _pressMs as Number = 0;

    function initialize(client as BoardClient, recorder as Recorder) {
        BehaviorDelegate.initialize();
        _client = client;
        _recorder = recorder;
        _touch = touchOnly();  // no UP / DOWN buttons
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

    //! Touch watches in Buttons mode (Setup -> Controls): START and BACK score.
    private function buttons() as Boolean {
        return _touch && buttonScoring();
    }

    //! Buttons mode, after the match or between tournament games: START and
    //! BACK keep their usual jobs (new match / next game, undo).
    private function scoring() as Boolean {
        return !_client.matchOver() && !_client.tournamentWaiting();
    }

    function onKeyPressed(evt as WatchUi.KeyEvent) as Boolean {
        var key = evt.getKey();
        if (buttons() && (key == WatchUi.KEY_ENTER || key == WatchUi.KEY_ESC)) {
            _pressKey = key;
            _pressMs = System.getTimer();
            return true;
        }
        return false;
    }

    //! Buttons mode: the action runs on release, so the press length decides.
    function onKeyReleased(evt as WatchUi.KeyEvent) as Boolean {
        var key = evt.getKey();
        if (!buttons() || _pressKey == null || key != _pressKey) {
            return false;
        }
        _pressKey = null;
        var hold = System.getTimer() - _pressMs >= HOLD_MS;
        if (key == WatchUi.KEY_ENTER) {
            if (hold) {
                askUndo();
            } else if (scoring()) {
                _client.point(_client.myTeam());
            } else {
                start();
            }
        } else if (hold) {
            showMenu();
        } else if (scoring()) {
            _client.point(other(_client.myTeam()));
        } else {
            askUndo();
        }
        return true;
    }

    //! Touch watches: tap the score of the team that won the rally (Buttons
    //! mode: taps do nothing, so a brushed screen never scores).
    function onTap(evt as WatchUi.ClickEvent) as Boolean {
        if (!_touch) {
            return false;  // falls through to onSelect (START)
        }
        if (buttonScoring()) {
            return true;
        }
        var now = System.getTimer();
        if (_lastTapMs != null) {
            var gap = now - (_lastTapMs as Number);
            if (gap >= 0 && gap < TAP_GAP_MS) {
                return true;
            }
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
        showMenu();
        return true;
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
            WatchUi.pushView(newMatchMenu(), new NewMatchServeDelegate(_client, 1), WatchUi.SLIDE_UP);
        } else {
            _client.sync();
        }
    }

    //! Touch watches: the START button (taps do not send keys). Buttons mode:
    //! START and BACK are handled on release (onKeyReleased).
    function onKey(evt as WatchUi.KeyEvent) as Boolean {
        var key = evt.getKey();
        if (buttons() && (key == WatchUi.KEY_ENTER || key == WatchUi.KEY_ESC)) {
            return true;
        }
        if (_touch && key == WatchUi.KEY_ENTER) {
            start();
            return true;
        }
        return false;
    }

    function onBack() as Boolean {  // BACK: undo, not exit (exit is in the menu)
        if (!buttons()) {  // Buttons mode: see onKeyReleased
            askUndo();
        }
        return true;
    }

    //! Own question: START is yes (BACK then START undoes; the system
    //! Confirmation would start on "No").
    private function askUndo() as Void {
        WatchUi.pushView(new UndoView(), new UndoDelegate(_client), WatchUi.SLIDE_IMMEDIATE);
    }

    //! Hold UP (touch watches: the system's menu hold, e.g. holding BACK). In
    //! Buttons mode the hold may never send a release (the system took the
    //! key), so the press is forgotten here and the menu opens now; a later
    //! release then goes to the menu, not to the score.
    function onMenu() as Boolean {
        _pressKey = null;
        showMenu();
        return true;
    }

    //! Only what applies now (the tree: README.md, "Menu"). After the match
    //! the likely next steps come first and the timeouts are gone.
    private function showMenu() as Void {
        var menu = new WatchUi.Menu2({:title => menuTitle("BeachRef")});
        if (buttons()) {  // BACK scores here: undo lives in the menu (and a long START)
            menu.addItem(new WatchUi.MenuItem(Tr.t("Undo"), Tr.t("the last action"), :undo, null));
        }
        var rec = _recorder.isActive();
        var over = _client.matchOver();
        var newMatch = new WatchUi.MenuItem(Tr.t("New match"), Tr.t("then: who serves"), :newMatch, null);
        var exit = rec ? new WatchUi.MenuItem(Tr.t("Save & exit"), Tr.t("activity to Garmin Connect"), :save, null)
                       : new WatchUi.MenuItem(Tr.t("Exit"), null, :exit, null);
        if (over) {
            menu.addItem(newMatch);
            menu.addItem(exit);
        } else if (_client.timeoutLeft() != null) {
            menu.addItem(new WatchUi.MenuItem(Tr.t("End timeout"), null, :endTimeout, null));
        } else {
            menu.addItem(new WatchUi.MenuItem(Tr.t("Timeout us"), null, :timeoutUs, null));
            menu.addItem(new WatchUi.MenuItem(Tr.t("Timeout them"), null, :timeoutThem, null));
        }
        if (_client.breakLeft() != null) {
            menu.addItem(new WatchUi.MenuItem(Tr.t("Stop break"), null, :stopBreak, null));
        } else {
            menu.addItem(new WatchUi.MenuItem(Tr.t("Break timer"), Tr.t("1-10 min"), :startBreak, null));
        }
        if (!over) {
            menu.addItem(newMatch);
        }
        menu.addItem(new WatchUi.MenuItem(Tr.t("Match settings"), settingsWhere(_client), :settings, null));
        menu.addItem(new WatchUi.MenuItem(Tr.t("Setup"), null, :setup, null));
        if (rec) {
            menu.addItem(new WatchUi.MenuItem(_recorder.isRecording() ? Tr.t("Pause recording") : Tr.t("Resume recording"),
                                              null, :pause, null));
        }
        if (!over) {
            menu.addItem(exit);
        }
        if (rec) {
            menu.addItem(new WatchUi.MenuItem(Tr.t("Discard & exit"), null, :discard, null));
        }
        WatchUi.pushView(menu, new MainMenuDelegate(_client, _recorder, menu), WatchUi.SLIDE_UP);
    }

}

//! "Match settings" sublabel: where the settings apply.
function settingsWhere(client as BoardClient) as String {
    return client.isLocal() ? Tr.t("this watch") : Tr.t("the board");
}

//! "Setup": one-time choices, out of the way during play.
function setupMenu(client as BoardClient) as WatchUi.Menu2 {
    var menu = new WatchUi.Menu2({:title => menuTitle(Tr.t("Setup"))});
    menu.addItem(new WatchUi.MenuItem(Tr.t("Mode"), modeText(client, client.mode()), :mode, null));
    if (client.mode() == BoardClient.MODE_BLE) {
        var code = client.boardCode();
        menu.addItem(new WatchUi.MenuItem(Tr.t("Find board"), code >= 0 ? BleFrames.boardName(code) : Tr.t("none yet"), :findBoard, null));
    }
    menu.addItem(new WatchUi.MenuItem(Tr.t("My team"), myTeamLabel(client, client.myTeam()), :myTeam, null));
    menu.addItem(new WatchUi.MenuItem(Tr.t("Tournament player #"), tourPlayerLabel(), :tourPlayer, null));
    if (touchOnly()) {
        menu.addItem(new WatchUi.MenuItem(Tr.t("Controls"), controlsLabel(), :controls, null));
    }
    menu.addItem(new WatchUi.MenuItem(Tr.t("Language"), Tr.label(Tr.setting()), :language, null));
    menu.addItem(new WatchUi.MenuItem("GPS", onOff(Recorder.gpsSetting()), :gps, null));
    menu.addItem(new WatchUi.MenuItem(Tr.t("Debug log"), onOff(Diag.enabled), :debugLog, null));
    menu.addItem(new WatchUi.MenuItem(Tr.t("Diagnostics"), Diag.memoryText(), :diag, null));
    return menu;
}

//! Menu titles. On Instinct models the title sits left of the round window
//! and the system breaks longer words ("BeachRe-f", "Переры-в"): there the
//! app draws it, on one line or two broken at a space.
function menuTitle(text as String) as String or WatchUi.Drawable {
    var sub = (WatchUi has :getSubscreen) ? WatchUi.getSubscreen() : null;
    return sub != null ? new MenuTitle(text, sub.x as Number) : text;
}

class MenuTitle extends WatchUi.Drawable {
    private var _text as String;
    private var _right as Number;  // the round window starts here

    function initialize(text as String, right as Number) {
        Drawable.initialize({});
        _text = text;
        _right = right;
    }

    function draw(dc as Graphics.Dc) as Void {
        var w = (_right < dc.getWidth() ? _right : dc.getWidth()) - 22;  // clear of the window's ring
        var x = 2 + w / 2;
        var y = dc.getHeight() / 2;
        var c = Graphics.TEXT_JUSTIFY_CENTER | Graphics.TEXT_JUSTIFY_VCENTER;
        dc.setColor(Graphics.COLOR_WHITE, Graphics.COLOR_TRANSPARENT);
        var font = Graphics.FONT_SMALL;
        if (dc.getTextWidthInPixels(_text, font) > w) {
            font = Graphics.FONT_XTINY;
        }
        var space = _text.find(" ");
        if (dc.getTextWidthInPixels(_text, font) <= w || space == null) {
            dc.drawText(x, y, font, _text, c);
            return;
        }
        var h = dc.getFontHeight(font) / 2;
        dc.drawText(x, y - h, font, _text.substring(0, space) as String, c);
        dc.drawText(x, y + h, font, _text.substring(space + 1, _text.length()) as String, c);
    }
}

function onOff(on as Boolean) as String {
    return on ? Tr.t("On") : Tr.t("Off");
}

//! A touch watch without UP / DOWN buttons (Venu 4 / X1): taps or START / BACK score.
function touchOnly() as Boolean {
    var ds = System.getDeviceSettings();
    return ds.isTouchScreen && (ds has :inputButtons) && (ds.inputButtons & System.BUTTON_INPUT_UP) == 0;
}

//! The "ButtonScoring" setting (also in the phone app): touch watches score
//! with START (us) and BACK (them) instead of taps.
function buttonScoring() as Boolean {
    var v = Application.Properties.getValue("ButtonScoring");
    return v instanceof Boolean ? v as Boolean : false;
}

function controlsLabel() as String {
    return buttonScoring() ? Tr.t("Buttons") : Tr.t("Tap");
}

//! Setup's "My team": in a board's tournament with "Tournament player #" set,
//! the team follows that player game by game (BoardClient.myTeam), so say so.
function myTeamLabel(client as BoardClient, team as String) as String {
    var p = tourPlayerSetting();
    var s = client.state;
    if (p > 0 && s != null && (s as Dictionary)["tp"] instanceof String) {
        return teamName(client, team) + " (" + Tr.t("follows") + " #" + p.toString() + ")";
    }
    return teamName(client, team);
}

//! The "TourPlayer" setting (also in the phone app): 0 = none, 1..5.
function tourPlayerSetting() as Number {
    var p = Application.Properties.getValue("TourPlayer");
    return p instanceof Number && p >= 0 && p <= 5 ? p as Number : 0;
}

function tourPlayerLabel() as String {
    var p = tourPlayerSetting();
    return p == 0 ? Tr.t("None") : "#" + p.toString();
}

function other(team as String) as String {
    return team.equals("A") ? "B" : "A";
}

//! The board's name for team "A" / "B", or "Team A" / "Team B" before the first reply.
function teamName(client as BoardClient, team as String) as String {
    var s = client.state;
    var n = s != null ? s[team.equals("A") ? "na" : "nb"] : null;
    return n instanceof String ? n : Tr.t("Team") + " " + team;
}

//! "UNDO?" (START: yes, BACK: no), drawn below the subscreen like "DISCARD?".
class UndoView extends WatchUi.View {
    function initialize() {
        View.initialize();
    }

    function onUpdate(dc as Graphics.Dc) as Void {
        dc.setColor(Graphics.COLOR_WHITE, Graphics.COLOR_BLACK);
        dc.clear();
        drawQuestion(dc, Tr.t("UNDO?"), Tr.t("the last action"), yesText(), "BACK: " + Tr.t("no"));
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
    var menu = new WatchUi.Menu2({:title => menuTitle(Tr.t("New match"))});
    menu.addItem(new WatchUi.MenuItem(Tr.t("We serve"), Tr.t("same teams, 0-0"), 0, null));
    menu.addItem(new WatchUi.MenuItem(Tr.t("They serve"), Tr.t("same teams, 0-0"), 1, null));
    return menu;
}

class NewMatchServeDelegate extends WatchUi.Menu2InputDelegate {
    private var _client as BoardClient;
    private var _levels as Number;  // views to close: 2 from the menu, 1 from START

    function initialize(client as BoardClient, levels as Number) {
        Menu2InputDelegate.initialize();
        _client = client;
        _levels = levels;
    }

    function onSelect(item as WatchUi.MenuItem) as Void {
        var us = _client.myTeam();
        _client.newMatch();
        _client.setServer((item.getId() as Number) == 0 ? us : other(us));
        popViews(_levels);
    }
}

//! Back to the score from a list opened on top of the menu.
function popViews(levels as Number) as Void {
    for (var i = 0; i < levels; i++) {
        WatchUi.popView(i == levels - 1 ? WatchUi.SLIDE_DOWN : WatchUi.SLIDE_IMMEDIATE);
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
        drawQuestion(dc, Tr.t("DISCARD?"), Tr.t("activity is lost"), yesText(), "BACK: " + Tr.t("no"));
    }
}

class DiscardDelegate extends WatchUi.BehaviorDelegate {
    private var _client as BoardClient;
    private var _recorder as Recorder;

    function initialize(client as BoardClient, recorder as Recorder) {
        BehaviorDelegate.initialize();
        _client = client;
        _recorder = recorder;
    }

    function onSelect() as Boolean {
        closeAndExit(_client, _recorder, true);
        return true;
    }

    function onBack() as Boolean {
        WatchUi.popView(WatchUi.SLIDE_IMMEDIATE);
        return true;
    }
}

//! Shown while Recorder.closeAsync lets the watch firmware finish saving or
//! discarding the activity before popping the score view.
class ClosingView extends WatchUi.View {
    private var _title as String;

    function initialize(title as String) {
        View.initialize();
        _title = title;
    }

    function onUpdate(dc as Graphics.Dc) as Void {
        dc.setColor(Graphics.COLOR_WHITE, Graphics.COLOR_BLACK);
        dc.clear();
        drawQuestion(dc, _title, Tr.t("please wait"), "", "");
    }
}

class ClosingDelegate extends WatchUi.BehaviorDelegate {
    function initialize() {
        BehaviorDelegate.initialize();
    }

    function onBack() as Boolean { return true; }
    function onSelect() as Boolean { return true; }
    function onMenu() as Boolean { return true; }
    function onTap(evt as WatchUi.ClickEvent) as Boolean { return true; }
    function onKey(evt as WatchUi.KeyEvent) as Boolean { return true; }

    function onDone() as Void {
        exitApp();
    }
}

//! Stops BLE/HTTP timers, shows a non-interactive closing screen, and runs
//! staged session teardown before leaving the app.
function closeAndExit(client as BoardClient, recorder as Recorder, discard as Boolean) as Void {
    client.stop();
    var del = new ClosingDelegate();
    WatchUi.switchToView(
        new ClosingView(discard ? Tr.t("DISCARDING...") : Tr.t("SAVING...")),
        del,
        WatchUi.SLIDE_IMMEDIATE
    );
    recorder.closeAsync(discard, del.method(:onDone));
}

//! Leaves the app the clean way: closing the score screen ends it, and
//! onStop runs (System.exit() is not a clean exit on the watch). Called from
//! the main menu or the "Discard?" screen, both one level above the score.
function exitApp() as Void {
    WatchUi.popView(WatchUi.SLIDE_IMMEDIATE);  // the menu / "Discard?"
    WatchUi.popView(WatchUi.SLIDE_IMMEDIATE);  // the score: the app stops
}

//! Submenus (Match settings, Setup) open on top of this menu: BACK there
//! returns here, BACK here to the score.
class MainMenuDelegate extends WatchUi.Menu2InputDelegate {
    private var _client as BoardClient;
    private var _recorder as Recorder;
    private var _menu as WatchUi.Menu2;

    function initialize(client as BoardClient, recorder as Recorder, menu as WatchUi.Menu2) {
        Menu2InputDelegate.initialize();
        _client = client;
        _recorder = recorder;
        _menu = menu;
    }

    function onSelect(item as WatchUi.MenuItem) as Void {
        var id = item.getId();
        var us = _client.myTeam();
        if (id == :undo) {
            _client.undo();
        } else if (id == :timeoutUs) {
            _client.timeout(us);
        } else if (id == :timeoutThem) {
            _client.timeout(other(us));
        } else if (id == :endTimeout) {
            _client.endTimeout();
        } else if (id == :stopBreak) {
            _client.stopBreak();
        } else if (id == :startBreak) {
            var list = new WatchUi.Menu2({:title => menuTitle(Tr.t("Break"))});
            for (var m = 1; m <= 10; m++) {
                list.addItem(new WatchUi.MenuItem(Tr.f("{} min", m), null, m * 60, null));
            }
            WatchUi.pushView(list, new BreakChoiceDelegate(_client), WatchUi.SLIDE_LEFT);
            return;
        } else if (id == :newMatch) {
            // BACK: back to the menu; a choice: straight to the score.
            WatchUi.pushView(newMatchMenu(), new NewMatchServeDelegate(_client, 2), WatchUi.SLIDE_LEFT);
            return;
        } else if (id == :setup) {
            // Mode changes where Match settings apply: Setup updates that sublabel.
            var i = _menu.findItemById(:settings);
            var where = i >= 0 ? _menu.getItem(i) : null;
            WatchUi.pushView(setupMenu(_client), new SetupDelegate(_client, _recorder, where), WatchUi.SLIDE_LEFT);
            return;
        } else if (id == :settings) {
            WatchUi.pushView(MatchSettings.menu(_client), new MatchSettingsDelegate(_client), WatchUi.SLIDE_LEFT);
            return;
        } else if (id == :pause) {
            if (_recorder.isRecording()) {
                _recorder.pause();
            } else {
                _recorder.resume();
            }
        } else if (id == :save) {
            closeAndExit(_client, _recorder, false);
            return;
        } else if (id == :discard) {
            WatchUi.switchToView(new DiscardView(), new DiscardDelegate(_client, _recorder), WatchUi.SLIDE_IMMEDIATE);
            return;
        } else if (id == :exit) {
            exitApp();
            return;
        }
        WatchUi.popView(WatchUi.SLIDE_DOWN);
    }
}

//! "Break timer" minutes list: starts the break and goes back to the score
//! (BACK: back to the menu).
class BreakChoiceDelegate extends WatchUi.Menu2InputDelegate {
    private var _client as BoardClient;

    function initialize(client as BoardClient) {
        Menu2InputDelegate.initialize();
        _client = client;
    }

    function onSelect(item as WatchUi.MenuItem) as Void {
        _client.startBreak(item.getId() as Number);
        popViews(2);
    }
}

//! "Setup" items: toggles stay in the menu to show the change; Find board and
//! Diagnostics open on top, so BACK returns to Setup.
class SetupDelegate extends WatchUi.Menu2InputDelegate {
    private var _client as BoardClient;
    private var _recorder as Recorder;
    private var _where as WatchUi.MenuItem?;  // the main menu's "Match settings"
    var relabel as Boolean = false;  // the language changed: the main menu below is stale

    function initialize(client as BoardClient, recorder as Recorder, where as WatchUi.MenuItem?) {
        Menu2InputDelegate.initialize();
        _client = client;
        _recorder = recorder;
        _where = where;
    }

    //! After a language change BACK goes straight to the score (the main
    //! menu below still has the old texts; it is built anew when opened).
    function onBack() as Void {
        if (relabel) {
            popViews(2);
        } else {
            WatchUi.popView(WatchUi.SLIDE_RIGHT);
        }
    }

    private function reopen() as Void {
        var del = new SetupDelegate(_client, _recorder, _where);
        del.relabel = relabel;
        WatchUi.switchToView(setupMenu(_client), del, WatchUi.SLIDE_IMMEDIATE);
    }

    function onSelect(item as WatchUi.MenuItem) as Void {
        var id = item.getId();
        if (id == :mode) {
            // Bluetooth -> web -> watch only -> Bluetooth (web needs a URL,
            // Bluetooth a watch that can use it).
            var was = _client.mode();
            var next = (was + 1) % 3;
            if (next == BoardClient.MODE_BLE && !BleLink.supported()) {
                next = BoardClient.MODE_WEB;
            }
            _client.setMode(next);
            if ((was == BoardClient.MODE_BLE) != (next == BoardClient.MODE_BLE)) {
                // "Find board" comes or goes with Bluetooth: rebuild Setup now.
                if (_where != null) {
                    (_where as WatchUi.MenuItem).setSubLabel(settingsWhere(_client));
                }
                reopen();
                return;
            }
            item.setSubLabel(modeText(_client, next));
            if (_where != null) {
                (_where as WatchUi.MenuItem).setSubLabel(settingsWhere(_client));
            }
        } else if (id == :findBoard) {
            WatchUi.pushView(new SearchView(), new SearchDelegate(), WatchUi.SLIDE_LEFT);
            _client.findBoards(new FoundHandler(_client, item).method(:onFound));
            return;
        } else if (id == :myTeam) {
            var us = _client.myTeam();
            _client.setMyTeam(other(us));
            item.setSubLabel(myTeamLabel(_client, _client.myTeam()));
        } else if (id == :tourPlayer) {
            var list = new WatchUi.Menu2({:title => menuTitle(Tr.t("Tournament #"))});
            list.addItem(new WatchUi.MenuItem(Tr.t("None"), Tr.t("use My team"), 0, null));
            for (var p = 1; p <= 5; p++) {
                list.addItem(new WatchUi.MenuItem("#" + p.toString(), null, p, null));
            }
            list.setFocus(tourPlayerSetting());
            WatchUi.pushView(list, new TourPlayerDelegate(item), WatchUi.SLIDE_LEFT);
            return;
        } else if (id == :controls) {
            Application.Properties.setValue("ButtonScoring", !buttonScoring());
            item.setSubLabel(controlsLabel());
        } else if (id == :language) {
            // Auto -> English -> Russian -> Auto. Every text changes: rebuild
            // Setup now; BACK then skips the stale main menu.
            Tr.setSetting((Tr.setting() + 1) % 3);
            relabel = true;
            reopen();
            return;
        } else if (id == :gps) {
            var on = !Recorder.gpsSetting();
            _recorder.setGps(on);
            item.setSubLabel(onOff(on));
        } else if (id == :debugLog) {
            Diag.setEnabled(!Diag.enabled);
            item.setSubLabel(onOff(Diag.enabled));
        } else if (id == :diag) {
            WatchUi.pushView(new DiagView(_client), new WatchUi.BehaviorDelegate(), WatchUi.SLIDE_LEFT);
            return;
        }
        WatchUi.requestUpdate();  // stay in the menu (Find board shows after reopening Setup)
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

//! "Yes" on a question screen: touch watches also take a tap.
function yesText() as String {
    return touchOnly() ? "START " + Tr.t("or tap") + ": " + Tr.t("yes") : "START: " + Tr.t("yes");
}

//! Top of a text block (designed on 176x176): below the subscreen where
//! there is one (Instinct 2 / 3), else moved up by `lift` so the block sits
//! in the middle of a round screen, away from its narrow bottom.
function blockTop(top as Number, lift as Number) as Number {
    var sub = (WatchUi has :getSubscreen) ? WatchUi.getSubscreen() : null;
    return sub != null ? top : top - lift;
}

//! A yes/no question (positions designed on 176x176, scaled to the screen).
function drawQuestion(dc as Graphics.Dc, title as String, line as String, yes as String, no as String) as Void {
    var x = dc.getWidth() / 2;
    var h = dc.getHeight();
    var c = Graphics.TEXT_JUSTIFY_CENTER | Graphics.TEXT_JUSTIFY_VCENTER;
    var y = blockTop(84, 33);  // the block's middle at 88 / 176 without a subscreen
    dc.drawText(x, h * y / 176, Graphics.FONT_SMALL, title, c);
    dc.drawText(x, h * (y + 26) / 176, Graphics.FONT_XTINY, line, c);
    dc.drawText(x, h * (y + 56) / 176, Graphics.FONT_XTINY, yes, c);
    dc.drawText(x, h * (y + 74) / 176, Graphics.FONT_XTINY, no, c);
}

//! "Us" / "Them": who serves first in the next set (asked after each set).
function firstServeMenu(title as String) as WatchUi.Menu2 {
    var menu = new WatchUi.Menu2({:title => menuTitle(title)});
    menu.addItem(new WatchUi.MenuItem(Tr.t("Us"), null, 0, null));
    menu.addItem(new WatchUi.MenuItem(Tr.t("Them"), null, 1, null));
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
    return m == BoardClient.MODE_BLE ? "Bluetooth" : (m == BoardClient.MODE_WEB ? Tr.t("Web (phone)") : Tr.t("Watch only"));
}

//! Setup's "Mode" sublabel: "Web (phone)" without a board URL scores on the
//! watch (as Watch only), so say so.
function modeText(client as BoardClient, m as Number) as String {
    return m == BoardClient.MODE_WEB && !client.hasUrl() ? Tr.t("Web: no URL, scores here") : modeLabel(m);
}

//! Find board: "SEARCHING" while the watch scans (8 s).
class SearchView extends WatchUi.View {
    function initialize() {
        View.initialize();
    }

    function onUpdate(dc as Graphics.Dc) as Void {
        dc.setColor(Graphics.COLOR_WHITE, Graphics.COLOR_BLACK);
        dc.clear();  // else the menu below shows through
        drawQuestion(dc, Tr.t("SEARCHING"), Tr.t("boards nearby"), "", "");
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
    private var _item as WatchUi.MenuItem;  // Setup's "Find board"

    function initialize(client as BoardClient, item as WatchUi.MenuItem) {
        _client = client;
        _item = item;
    }

    function onFound(found as Dictionary) as Void {
        var menu = new WatchUi.Menu2({:title => menuTitle(Tr.t("Boards"))});
        var names = found.keys();
        for (var i = 0; i < names.size(); i++) {
            var name = names[i] as String;
            menu.addItem(new WatchUi.MenuItem(name, found[name] == true ? Tr.t("pairing open") : Tr.t("say: pair watch"), name, null));
        }
        if (names.size() == 0) {
            menu.addItem(new WatchUi.MenuItem(Tr.t("None found"), Tr.t("board on? in range?"), :none, null));
        }
        WatchUi.switchToView(menu, new BoardChoiceDelegate(_client, _item), WatchUi.SLIDE_LEFT);  // replaces SEARCHING
    }
}

class BoardChoiceDelegate extends WatchUi.Menu2InputDelegate {
    private var _client as BoardClient;
    private var _item as WatchUi.MenuItem;

    function initialize(client as BoardClient, item as WatchUi.MenuItem) {
        Menu2InputDelegate.initialize();
        _client = client;
        _item = item;
    }

    function onSelect(item as WatchUi.MenuItem) as Void {
        var id = item.getId();
        if (id instanceof String && id.length() == 7) {  // "BR-4821"
            var code = id.substring(3, 7);
            if (code != null && code.toNumber() != null) {
                _client.chooseBoard(code.toNumber() as Number);
                _item.setSubLabel(id);
            }
        }
        WatchUi.popView(WatchUi.SLIDE_RIGHT);
    }
}
