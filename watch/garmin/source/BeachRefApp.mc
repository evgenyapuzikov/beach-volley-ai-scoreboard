// SPDX-License-Identifier: MIT
//
// BeachRef for Garmin watches: score the BeachRef board from the wrist.
// A thin client of the watch protocol (docs/watch_protocol.md).

import Toybox.Application;
import Toybox.Lang;
import Toybox.WatchUi;

class BeachRefApp extends Application.AppBase {
    private var _client as BoardClient?;

    function initialize() {
        AppBase.initialize();
    }

    function onStart(state as Dictionary?) as Void {
        _client = new BoardClient();
        (_client as BoardClient).start();
    }

    function onStop(state as Dictionary?) as Void {
        if (_client != null) {
            (_client as BoardClient).stop();
        }
    }

    function getInitialView() as [WatchUi.Views] or [WatchUi.Views, WatchUi.InputDelegates] {
        var client = _client as BoardClient;
        return [new ScoreView(client), new ScoreDelegate(client)];
    }

    //! New URL / token / team from the Connect IQ phone app.
    function onSettingsChanged() as Void {
        if (_client != null) {
            (_client as BoardClient).loadSettings();
            (_client as BoardClient).sync();
        }
        WatchUi.requestUpdate();
    }
}
