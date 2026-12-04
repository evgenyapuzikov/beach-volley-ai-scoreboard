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
// With the "Gps" setting (off by default; watch menu: GPS) the activity also
// records a GPS track: continuous location events while recording.

import Toybox.Activity;
import Toybox.ActivityRecording;
import Toybox.Application;
import Toybox.FitContributor;
import Toybox.Lang;
import Toybox.Position;

class Recorder {
    const SPORT_VOLLEYBALL = 75;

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
    private var _gps as Boolean = false;  // location events on

    function initialize() {
    }

    function isActive() as Boolean {
        return _session != null;
    }

    function isRecording() as Boolean {
        return _session != null && (_session as ActivityRecording.Session).isRecording();
    }

    function start() as Void {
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
            (_session as ActivityRecording.Session).start();
        }
    }

    //! Keeps the score fields current; writes a lap when a set is won.
    function update(s as Dictionary, us as String) as Void {
        if (_session == null) {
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
                resume();
            }
            _autoPaused = false;
        }
        _over = over;
    }

    //! Saves the activity (it syncs to Garmin Connect through the phone).
    function save() as Void {
        enableGps(false);  // first: no location events left behind the session
        if (_session != null) {
            var session = _session as ActivityRecording.Session;
            _session = null;
            close(session, false);
        }
    }

    //! Throws the activity away. If the watch refuses, it is saved instead:
    //! an unwanted activity in Garmin Connect is better than a recording left
    //! running in the background (it blocks sleep tracking and drains the
    //! battery; reported on an Enduro 3).
    function discard() as Void {
        enableGps(false);
        if (_session != null) {
            var session = _session as ActivityRecording.Session;
            _session = null;
            if (!close(session, true)) {
                Diag.error("discard refused: saving instead");
                close(session, false);
            }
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
                Diag.log("activity " + what + " ok");
                return true;
            }
            Diag.error("activity " + what + " failed");
        } catch (e) {
            Diag.error("activity " + what + " threw");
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
