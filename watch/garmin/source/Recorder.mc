// SPDX-License-Identifier: MIT
//
// Records the match as a Garmin activity: the watch itself records heart
// rate, calories and time; this adds the score as custom FIT data (shown in
// Garmin Connect after the activity syncs from the phone):
//   record  "Us" / "Them"            current set score (charts over time)
//   lap     "Set us" / "Set them"    final score of each set (one lap per set)
//   session "Sets us" / "Sets them"  sets won
// Volleyball is FIT sport 75 (Activity.SPORT_VOLLEYBALL, API 4.1.6); older
// devices such as the Instinct 2 (API 3.4) get the number directly.
// "Into the sea" (Sea.mc) records the swim as a lap of its own.
// With the "Gps" setting (off by default; watch menu: GPS) the activity also
// records a GPS track: continuous location events while recording.

import Toybox.Activity;
import Toybox.ActivityRecording;
import Toybox.Application;
import Toybox.FitContributor;
import Toybox.Lang;
import Toybox.Position;
import Toybox.Timer;

class Recorder {
    const SPORT_VOLLEYBALL = 75;
    const CLOSE_TICK_MS = 250;
    const STOP_WAIT_TICKS = 4;   // up to 1.0 s for stop() to settle
    const OFF_MIN_TICKS = 2;     // at least 0.5 s before exiting
    const OFF_WAIT_TICKS = 8;    // up to 2.0 s for TIMER_STATE_OFF

    private var _session as ActivityRecording.Session? = null;
    private var _us as FitContributor.Field? = null;
    private var _them as FitContributor.Field? = null;
    private var _setUs as FitContributor.Field? = null;
    private var _setThem as FitContributor.Field? = null;
    private var _setsUs as FitContributor.Field? = null;
    private var _setsThem as FitContributor.Field? = null;
    private var _laps as Number = -1;  // sets already written as laps; -1 = not yet known
    private var _set as Number = 0;    // set number of the last update
    private var _over as Boolean = false;  // the match was over at the last update
    private var _autoPaused as Boolean = false;
    private var _seaPaused as Boolean = false;  // pause again after "Into the sea"
    private var _inSea as Boolean = false;
    private var _lapOnResume as Boolean = false;  // the swim's lap ends when recording resumes
    private var _gps as Boolean = false;  // location events on
    private var _closeTimer as Timer.Timer? = null;
    private var _closingSession as ActivityRecording.Session? = null;
    private var _closingDiscard as Boolean = false;
    private var _closePhase as Number = 0;  // 0 idle, 1 waiting stop, 2 waiting TIMER_STATE_OFF
    private var _closeTicks as Number = 0;
    private var _onClosed as Method? = null;
    // Deferred start: the session and GPS start on the first client tick
    // (~1 s after launch), not inside onStart. Starting them during the app's
    // launch crashed an Instinct 2 (17.22) into a reboot.
    private var _startPending as Boolean = false;
    private var _lastState as Dictionary? = null;  // score seen before the session started
    private var _lastUs as String = "A";

    function initialize() {
    }

    function isActive() as Boolean {
        return _session != null || _closingSession != null;
    }

    function isRecording() as Boolean {
        return _session != null && (_session as ActivityRecording.Session).isRecording();
    }

    //! Called from onStart: the activity starts on the next tick().
    function startSoon() as Void {
        _startPending = _session == null && (Toybox has :ActivityRecording);
    }

    //! Once a second (BoardClient.onTick; no timer of its own: older watches
    //! allow only a few). Starts a pending activity with the current score.
    function tick() as Void {
        if (!_startPending || _closePhase != 0) {
            return;
        }
        _startPending = false;
        start();
        Diag.log("activity started");
        if (_lastState != null) {
            update(_lastState as Dictionary, _lastUs);
            _lastState = null;
        }
    }

    function start() as Void {
        _startPending = false;
        if (_session != null || !(Toybox has :ActivityRecording)) {
            return;
        }
        var session;
        try {
            session = ActivityRecording.createSession({
                :name => "Beach Volley",
                :sport => SPORT_VOLLEYBALL as Activity.Sport,
                :subSport => Activity.SUB_SPORT_GENERIC
            });
        } catch (e) {
            // Older firmware may not know sport 75: record a generic activity
            // instead of failing at launch.
            Diag.error("volleyball sport refused: generic");
            session = ActivityRecording.createSession({
                :name => "Beach Volley",
                :sport => Activity.SPORT_GENERIC,
                :subSport => Activity.SUB_SPORT_GENERIC
            });
        }
        var u8 = FitContributor.DATA_TYPE_UINT8;
        _us = session.createField("us", 0, u8, {:mesgType => FitContributor.MESG_TYPE_RECORD, :units => "pts"});
        _them = session.createField("them", 1, u8, {:mesgType => FitContributor.MESG_TYPE_RECORD, :units => "pts"});
        _setUs = session.createField("set_us", 2, u8, {:mesgType => FitContributor.MESG_TYPE_LAP, :units => "pts"});
        _setThem = session.createField("set_them", 3, u8, {:mesgType => FitContributor.MESG_TYPE_LAP, :units => "pts"});
        _setsUs = session.createField("sets_us", 4, u8, {:mesgType => FitContributor.MESG_TYPE_SESSION, :units => "sets"});
        _setsThem = session.createField("sets_them", 5, u8, {:mesgType => FitContributor.MESG_TYPE_SESSION, :units => "sets"});
        if (gpsSetting()) {
            enableGps(true);  // before start: the track begins with the activity
        }
        session.start();
        _session = session;
        _laps = -1;  // the first state sets the baseline (sets won before the app started)
        _set = 0;
    }

    //! The "Gps" setting (kept between app starts; off after installation).
    static function gpsSetting() as Boolean {
        var v = Application.Properties.getValue("Gps");
        return v instanceof Boolean ? v as Boolean : false;
    }

    //! Watch menu: GPS on / off. Applies to a running activity at once.
    function setGps(on as Boolean) as Void {
        Application.Properties.setValue("Gps", on);
        if (_session != null) {
            enableGps(on);
        }
    }

    //! The phone app changed the GPS setting: apply it (no write back).
    function syncGps() as Void {
        if (_session != null) {
            enableGps(gpsSetting());
        }
    }

    private function enableGps(on as Boolean) as Void {
        if (!(Toybox has :Position) || on == _gps) {
            return;
        }
        try {
            if (on) {
                Position.enableLocationEvents(Position.LOCATION_CONTINUOUS, method(:onPosition));
            } else {
                Position.enableLocationEvents(Position.LOCATION_DISABLE, null);
            }
            _gps = on;
        } catch (e) {
            Diag.error("gps: " + (on ? "on" : "off") + " failed");
        }
    }

    //! The recording session takes the positions itself; nothing to do here.
    function onPosition(info as Position.Info) as Void {
    }

    function pause() as Void {
        if (isRecording()) {
            (_session as ActivityRecording.Session).stop();
        }
    }

    function resume() as Void {
        if (_session != null && !isRecording()) {
            var session = _session as ActivityRecording.Session;
            session.start();
            if (_lapOnResume) {
                session.addLap();
            }
            _lapOnResume = false;
        }
    }

    //! "Into the sea" (Sea.mc): the swim is a lap of its own, without a set
    //! score, recorded also after the match (the recording pauses at the
    //! match end) or from a pause; afterwards the recording is paused again
    //! if it was (the swim's lap then ends at save, or when recording
    //! resumes: no empty lap). update() leaves laps and pausing alone meanwhile.
    function seaStart() as Void {
        if (_session == null) {
            return;
        }
        _seaPaused = !isRecording();
        _inSea = true;
        _lapOnResume = false;  // an earlier swim's lap ends here, not twice
        resume();
        (_session as ActivityRecording.Session).addLap();  // ends the set's (or the last swim's) lap
        set(_setUs, 0);
        set(_setThem, 0);
    }

    function seaEnd() as Void {
        if (_session == null) {
            return;
        }
        _inSea = false;
        if (_seaPaused) {
            pause();
            _lapOnResume = true;
        } else {
            (_session as ActivityRecording.Session).addLap();  // the next update() fills the set score
        }
        _seaPaused = false;
    }

    //! Keeps the score fields current; writes a lap when a set is won.
    function update(s as Dictionary, us as String) as Void {
        if (_session == null) {
            if (_startPending) {
                _lastState = s;  // applied when the session starts (tick)
                _lastUs = us;
            }
            return;
        }
        var them = us.equals("A") ? "B" : "A";
        var a = num(s, us.toLower());
        var b = num(s, them.toLower());
        set(_us, a);
        set(_them, b);
        var setsUs = num(s, "s" + us.toLower());
        var setsThem = num(s, "s" + them.toLower());
        set(_setsUs, setsUs);
        set(_setsThem, setsThem);
        // The reply after a set-winning point still shows that set's final score.
        var finished = setsUs + setsThem;
        var curSet = num(s, "set");
        var over = false;
        if (s["win"] != null) {
            over = true;
        }
        if (_lapOnResume && !over && _over && _autoPaused) {
            resume();  // a new match (or the final point undone) after a swim: its lap ends first
        }
        if (_inSea || _lapOnResume) {
            // Swimming, or paused after a swim with its lap still open: that lap
            // keeps no set score. A match that ends during the swim pauses after
            // it, one that starts on the board does not.
            if (_inSea && over != _over) {
                _seaPaused = over;
                _autoPaused = over;
            }
            _laps = finished;
            _set = curSet;
            _over = over;
            return;
        }
        if (_laps < 0) {
            set(_setUs, a);    // the lap fields follow the current set, so each lap
            set(_setThem, b);  // (and the closing one at save) has its set's score
            _laps = finished;  // baseline: sets won before the app started
            _set = curSet;
            _over = over;
            return;
        }
        if (finished > _laps) {
            // A won set closes its lap; the match's last set is closed by the
            // lap Garmin writes at save instead (no empty lap after the match).
            // If 20 s polling skipped past the set-ending state into the next set
            // (curSet != _set), close the lap before overwriting _setUs/_setThem.
            if (curSet == _set) {
                set(_setUs, a);
                set(_setThem, b);
                if (!over) {
                    (_session as ActivityRecording.Session).addLap();
                }
            } else {
                if (!over) {
                    (_session as ActivityRecording.Session).addLap();
                }
                set(_setUs, a);
                set(_setThem, b);
            }
            _laps = finished;
        } else {
            set(_setUs, a);
            set(_setThem, b);
            if (finished < _laps) {
                _laps = finished;  // undo or a new match
            }
        }
        _set = curSet;
        // Match over: pause, so the time after the final point is not counted.
        // A new match (or undoing the final point) resumes. Transitions only,
        // so a manual resume after the match is not undone by the next sync.
        if (over && !_over) {
            if (isRecording()) {
                pause();
                _autoPaused = true;
            }
        } else if (!over && _over) {
            if (_autoPaused && !isRecording()) {
                // A new match (0-0 or so) starts a lap of its own; the final
                // point undone goes on in the old one.
                _lapOnResume = finished == 0 && a + b < 4;
                resume();
            }
            _autoPaused = false;
        }
        _over = over;
    }

    //! Staged teardown for Save & exit / Discard & exit: stops recording,
    //! yields so the firmware settles, calls save()/discard() (with save fallback
    //! if discard is refused), then waits for Activity.TIMER_STATE_OFF before
    //! invoking onDone.
    function closeAsync(discard as Boolean, onDone as Method) as Void {
        if (_closePhase != 0) {
            return;
        }
        _startPending = false;
        enableGps(false);  // first: no location events left behind the session
        clearFields();
        if (_session == null) {
            onDone.invoke();
            return;
        }
        _closingSession = _session;
        _session = null;
        _closingDiscard = discard;
        _onClosed = onDone;
        _closeTicks = 0;
        var session = _closingSession as ActivityRecording.Session;
        var rec = session.isRecording();
        var what = discard ? "discard" : "save";
        Diag.log("activity " + what + " begin rec=" + (rec ? "1" : "0") + " ts=" + timerStateText());
        if (rec) {
            try {
                session.stop();
            } catch (e) {
                Diag.error("activity stop threw");
            }
            _closePhase = 1;
        } else {
            finishClose();
        }
        _closeTimer = new Timer.Timer();
        (_closeTimer as Timer.Timer).start(method(:onCloseTick), CLOSE_TICK_MS, true);
    }

    function onCloseTick() as Void {
        _closeTicks += 1;
        var what = _closingDiscard ? "discard" : "save";
        if (_closePhase == 1) {
            var stillRec = _closingSession != null && (_closingSession as ActivityRecording.Session).isRecording();
            if (!stillRec || _closeTicks >= STOP_WAIT_TICKS) {
                Diag.log("activity " + what + " stopped ticks=" + _closeTicks.toString() +
                         " rec=" + (stillRec ? "1" : "0") + " ts=" + timerStateText());
                _closeTicks = 0;
                finishClose();
            }
            return;
        }
        var off = timerStateOff();
        if ((_closeTicks >= OFF_MIN_TICKS && off) || _closeTicks >= OFF_WAIT_TICKS) {
            if (off) {
                Diag.log("activity " + what + " done ticks=" + _closeTicks.toString() + " ts=" + timerStateText());
            } else {
                Diag.error("activity " + what + " timeout ts=" + timerStateText());
            }
            stopCloseTimer();
            _closePhase = 0;
            var cb = _onClosed;
            _onClosed = null;
            if (cb != null) {
                (cb as Method).invoke();
            }
        }
    }

    private function finishClose() as Void {
        _closePhase = 2;
        if (_closingSession == null) {
            return;
        }
        var session = _closingSession as ActivityRecording.Session;
        _closingSession = null;
        if (!close(session, _closingDiscard) && _closingDiscard) {
            Diag.error("discard refused: saving instead");
            close(session, false);
        }
    }

    private function stopCloseTimer() as Void {
        if (_closeTimer != null) {
            (_closeTimer as Timer.Timer).stop();
            _closeTimer = null;
        }
    }

    private function clearFields() as Void {
        _us = null;
        _them = null;
        _setUs = null;
        _setThem = null;
        _setsUs = null;
        _setsThem = null;
    }

    private function timerStateOff() as Boolean {
        var info = Activity.getActivityInfo();
        if (info == null || !(info has :timerState)) {
            return true;
        }
        var st = info.timerState;
        return st == null || st == Activity.TIMER_STATE_OFF;
    }

    private function timerStateText() as String {
        var info = Activity.getActivityInfo();
        if (info == null || !(info has :timerState)) {
            return "?";
        }
        var st = info.timerState;
        if (st == null) {
            return "?";
        }
        if (st == Activity.TIMER_STATE_OFF) {
            return "OFF";
        } else if (st == Activity.TIMER_STATE_STOPPED) {
            return "STOPPED";
        } else if (st == Activity.TIMER_STATE_PAUSED) {
            return "PAUSED";
        } else if (st == Activity.TIMER_STATE_ON) {
            return "ON";
        }
        return st.toString();
    }

    //! Saves the activity synchronously (e.g. from AppBase.onStop).
    function save() as Void {
        _startPending = false;
        enableGps(false);  // first: no location events left behind the session
        clearFields();
        stopCloseTimer();
        _closePhase = 0;
        _onClosed = null;
        if (_closingSession != null) {
            finishClose();
            _closePhase = 0;
        }
        if (_session != null) {
            var session = _session as ActivityRecording.Session;
            _session = null;
            close(session, false);
        }
    }

    //! Stops the session, then discards or saves it; true when the watch
    //! accepted it.
    private function close(session as ActivityRecording.Session, discard as Boolean) as Boolean {
        var what = discard ? "discard" : "save";
        try {
            if (session.isRecording()) {
                session.stop();
            }
            var ok = discard ? session.discard() : session.save();
            if (ok) {
                Diag.log("activity " + what + " ok ts=" + timerStateText());
                return true;
            }
            Diag.error("activity " + what + " failed ts=" + timerStateText());
        } catch (e) {
            Diag.error("activity " + what + " threw ts=" + timerStateText());
        }
        return false;
    }

    private function set(field as FitContributor.Field?, value as Number) as Void {
        if (field != null) {
            (field as FitContributor.Field).setData(value);
        }
    }

    private function num(s as Dictionary, key as String) as Number {
        var v = s[key];
        return v instanceof Number ? v : 0;
    }
}
