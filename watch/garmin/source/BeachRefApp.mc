// SPDX-License-Identifier: MIT
//
// BeachRef for Garmin watches: score the BeachRef board from the wrist.
// A thin client of the watch protocol (docs/watch_protocol.md).

import Toybox.Application;
import Toybox.Lang;
import Toybox.WatchUi;

class BeachRefApp extends Application.AppBase {
    private var _client as BoardClient?;
    private var _recorder as Recorder = new Recorder();

    function initialize() {
        AppBase.initialize();
    }

    function onStart(state as Dictionary?) as Void {
        Diag.load();
        Tr.load();
        var record = Application.Properties.getValue("Record");
        if (!(record instanceof Boolean) || record) {
            _recorder.startSoon();  // on the first tick (~1 s), not during launch; saved via the menu
        }
        _client = new BoardClient(_recorder);
        (_client as BoardClient).start();
        Diag.log("start " + Diag.VERSION + ((_client as BoardClient).isLocal() ? " watch only" : " scoreboard"));
    }

    function onStop(state as Dictionary?) as Void {
        if (_client != null) {
            (_client as BoardClient).stop();
        }
        _recorder.save();  // closed without "Save" / "Discard": keep the activity
    }

    function getInitialView() as [WatchUi.Views] or [WatchUi.Views, WatchUi.InputDelegates] {
        var client = _client as BoardClient;
        return [new ScoreView(client, _recorder), new ScoreDelegate(client, _recorder)];
    }

    //! New URL / token / team from the Connect IQ phone app.
    function onSettingsChanged() as Void {
        Diag.load();
        Tr.load();
        _recorder.syncGps();  // the phone's GPS switch applies at once
        if (_client != null) {
            (_client as BoardClient).loadSettings();
            (_client as BoardClient).sync();
        }
        WatchUi.requestUpdate();
    }
}
