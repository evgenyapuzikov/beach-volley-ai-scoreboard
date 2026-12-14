// SPDX-License-Identifier: MIT
//
// Bluetooth LE link to the board (docs/watch_ble.md): scan for "BR-xxxx",
// connect, subscribe to State, say HELLO (or PAIR after Find board), then
// carry the watch protocol's messages as 20-byte frames. BoardClient sees the
// same replies as over HTTPS ({"ok", "dup", "error", "s"} through onReceive),
// so its queue, seq retries, alerts and recording work unchanged.
//
// Connect IQ allows one GATT operation at a time: every request sets _busy
// until its callback, and an Info read or intent write asked for meanwhile
// waits (_needInfo, _queued) and runs from next(). The setup is a chain of
// callbacks (descriptor write -> Info read -> HELLO write -> State
// notification) and the client sends one message at a time.
//
// While the board is not found the watch scans in bursts (SCAN_MS on,
// PAUSE_MS off) to save battery.

import Toybox.Application;
import Toybox.BluetoothLowEnergy;
import Toybox.Lang;
import Toybox.Math;
import Toybox.System;
import Toybox.Time;
import Toybox.Timer;

class BleLink extends BluetoothLowEnergy.BleDelegate {
    enum {
        IDLE,
        SCANNING,    // looking for the chosen board
        CONNECTING,
        SETUP,       // subscribing, reading Info, HELLO / PAIR
        READY,
        FINDING,     // Find board: collecting the boards in range
    }

    const REPLY_MS = 3000;   // no State ack by then: the client retries
    const RESCAN_MS = 3000;  // after a lost connection
    const FIND_MS = 8000;
    const SCAN_MS = 8000;    // looking for the board: scan this long ...
    const PAUSE_MS = 12000;  // ... then rest this long
    const CONNECT_MS = 30000;  // found but not connected by then: search again (an Instinct 2 takes 7+ s to discover the services)
    // Setup (subscribe, Info, HELLO) not done by then: connect again. Counted
    // from the link coming up, so it includes service discovery (7+ s on an
    // Instinct 2) and the first requests at a 1 s connection interval.
    const SETUP_MS = 30000;
    const INFO_MS = 15000;     // Info re-read at most this often while nothing changes

    var linkState as Number = IDLE;
    var lastError as String? = null;  // "not paired", "pairing closed", ...

    private var _client as BoardClient;
    private var _code as Number = -1;
    private var _pair as Boolean = false;  // send PAIR instead of HELLO (after Find board)
    private var _device as BluetoothLowEnergy.Device? = null;
    private var _intent as BluetoothLowEnergy.Characteristic? = null;
    private var _state as BluetoothLowEnergy.Characteristic? = null;
    private var _info as BluetoothLowEnergy.Characteristic? = null;
    private var _na as String = "Team 1";
    private var _nb as String = "Team 2";
    private var _tour as Dictionary? = null;  // tournament fields from Info
    private var _lastS as Dictionary? = null;  // last state, re-sent when Info changes
    private var _pending as Dictionary? = null;  // message waiting for its State frame
    private var _hello as Boolean = false;       // HELLO / PAIR waiting for its State frame
    private var _lastCounter as Number = -1;
    private var _loggedAck as Number = -1;  // debug log: last ack written
    private var _timer as Timer.Timer = new Timer.Timer();
    private var _timerFor as Symbol? = null;  // :reply, :rescan, :scanPause, :connect, :setup, :find
    private var _found as Dictionary = {};     // Find board: name -> pairing open
    private var _onFound as Method? = null;
    private var _registered as Boolean = false;
    private var _busy as Boolean = false;         // a GATT request awaits its callback
    private var _needInfo as Boolean = false;     // read Info once the link is free
    private var _queued as ByteArray? = null;     // intent write waiting for the link
    private var _serviceUuid as BluetoothLowEnergy.Uuid? = null;  // made once (every advertisement is checked)
    private var _infoKey as Number = -1;  // score / sets / win at the last Info read
    private var _infoMs as Number = 0;    // System.getTimer() of the last Info read

    function initialize(client as BoardClient) {
        BleDelegate.initialize();
        _client = client;
    }

    static function supported() as Boolean {
        return Toybox has :BluetoothLowEnergy;
    }

    // ---- Control -----------------------------------------------------------------

    //! Connect to board `code`; `pair` sends PAIR (the board must be in pairing).
    function start(code as Number, pair as Boolean) as Void {
        stop();
        _code = code;
        _pair = pair;
        lastError = null;
        if (!prepare()) {
            return;
        }
        linkState = SCANNING;
        scan(true);
        startTimer(:scanPause, SCAN_MS);
        Diag.log("ble: searching " + BleFrames.boardName(code) + (pair ? " (pair)" : ""));
    }

    function stop() as Void {
        stopTimer();
        var hadPending = _pending != null;
        var dev = _device;
        if (linkState == SCANNING || linkState == FINDING) {
            scan(false);
        }
        _device = null;
        _intent = null;
        _state = null;
        _info = null;
        _pending = null;
        _hello = false;
        clearGatt();
        linkState = IDLE;
        if (dev != null) {
            try {
                BluetoothLowEnergy.unpairDevice(dev);
            } catch (e) {
                // already gone
            }
        }
        if (hadPending) {
            _client.onBleCancelled();
        }
    }

    //! Find board: scan for FIND_MS, then onFound(found as Dictionary name -> pairing open).
    function find(onFound as Method) as Void {
        stop();
        if (!prepare()) {
            onFound.invoke({});
            return;
        }
        _found = {};
        _onFound = onFound;
        linkState = FINDING;
        scan(true);
        startTimer(:find, FIND_MS);
    }

    //! One watch protocol message. False if the link is not ready (the
    //! client then counts it as offline and retries later).
    function send(msg as Dictionary) as Boolean {
        if (linkState != READY || _intent == null) {
            return false;
        }
        _pending = msg;
        var bytes = BleFrames.encodeIntent(msg);
        if (_busy) {
            _queued = bytes;  // after the running request (next())
        } else if (!write(bytes)) {
            _pending = null;
            return false;
        }
        startTimer(:reply, REPLY_MS);
        return true;
    }

    // ---- BleDelegate ---------------------------------------------------------------

    function onScanResults(results as BluetoothLowEnergy.Iterator) as Void {
        for (var r = results.next(); r != null; r = results.next()) {
            var result = r as BluetoothLowEnergy.ScanResult;
            if (!hasService(result)) {
                continue;
            }
            var name = result.getDeviceName();
            if (!(name instanceof String)) {
                continue;
            }
            if (linkState == FINDING) {
                var data = result.getManufacturerSpecificData(BleFrames.COMPANY);
                _found[name] = data != null && data.size() > 0 && (data[0] & 1) != 0;
            } else if (linkState == SCANNING && name.equals(BleFrames.boardName(_code))) {
                scan(false);
                stopTimer();  // the scan / pause cycle
                linkState = CONNECTING;
                Diag.log("ble: found, connecting");
                try {
                    _device = BluetoothLowEnergy.pairDevice(result);
                    startTimer(:connect, CONNECT_MS);  // the board may leave range right now
                } catch (e) {
                    Diag.error("ble: connect failed");
                    retryLater();
                }
                return;
            }
        }
    }

    function onConnectedStateChanged(device as BluetoothLowEnergy.Device,
                                     state as BluetoothLowEnergy.ConnectionState) as Void {
        Diag.log("ble: link " + (state == BluetoothLowEnergy.CONNECTION_STATE_CONNECTED ? "up" : "down") +
                 " in state " + linkState);
        if (state == BluetoothLowEnergy.CONNECTION_STATE_CONNECTED) {
            if (linkState == SCANNING) {
                // The board came back in range: the watch OS reconnects a paired
                // device by itself (lost() keeps the pairing). Take that link
                // instead of dropping it and pairing again.
                scan(false);
                _device = device;
                linkState = CONNECTING;
            }
            if (linkState != CONNECTING) {
                try {
                    BluetoothLowEnergy.unpairDevice(device);
                } catch (e) {
                    // ignore
                }
                return;
            }
            stopTimer();  // :connect
            var service = device.getService(BluetoothLowEnergy.stringToUuid(BleFrames.SERVICE));
            if (service == null) {
                Diag.error("ble: no BeachRef service");
                retryLater();
                return;
            }
            _intent = service.getCharacteristic(BluetoothLowEnergy.stringToUuid(BleFrames.INTENT));
            _state = service.getCharacteristic(BluetoothLowEnergy.stringToUuid(BleFrames.STATE));
            _info = service.getCharacteristic(BluetoothLowEnergy.stringToUuid(BleFrames.INFO));
            if (_intent == null || _state == null || _info == null) {
                Diag.error("ble: characteristics missing");
                retryLater();
                return;
            }
            linkState = SETUP;
            startTimer(:setup, SETUP_MS);  // a lost GATT callback must not wedge the setup
            // 1. Notifications on State.
            var cccd = (_state as BluetoothLowEnergy.Characteristic).getDescriptor(BluetoothLowEnergy.cccdUuid());
            if (cccd != null) {
                try {
                    cccd.requestWrite([0x01, 0x00]b);
                    _busy = true;
                } catch (e) {
                    retryLater();
                }
            } else {
                readInfo();
            }
        } else {
            if (linkState == IDLE || linkState == FINDING || _device == null) {
                return;
            }
            Diag.log("ble: disconnected");
            lost();
        }
    }

    function onDescriptorWrite(descriptor as BluetoothLowEnergy.Descriptor, status as BluetoothLowEnergy.Status) as Void {
        _busy = false;
        Diag.log("ble: subscribe status " + status);
        if (linkState != SETUP) {
            return;
        }
        if (status != BluetoothLowEnergy.STATUS_SUCCESS) {
            Diag.error("ble: subscribe failed");
            retryLater();  // at once, not after the HELLO timeout
            return;
        }
        readInfo();  // 2.
    }

    function onCharacteristicRead(characteristic as BluetoothLowEnergy.Characteristic,
                                  status as BluetoothLowEnergy.Status, value as ByteArray) as Void {
        _busy = false;
        Diag.log("ble: info status " + status + " " + value.size() + " B");
        if (linkState != SETUP && linkState != READY) {
            return;
        }
        if (status != BluetoothLowEnergy.STATUS_SUCCESS) {
            if (linkState == SETUP) {
                Diag.error("ble: info read failed");
                retryLater();
            } else {
                next();  // keep the old names; the next game reads again
            }
            return;
        }
        var info = BleFrames.decodeInfo(value);
        if (linkState == SETUP && (info == null || (info["code"] as Number) != _code)) {
            // The watch OS may reconnect a board paired earlier (lost() keeps
            // the pairing): only the chosen board will do.
            Diag.error("ble: wrong board");
            retryLater();
            return;
        }
        if (info != null) {
            _na = info["na"] as String;
            _nb = info["nb"] as String;
            _tour = info["tour"] as Dictionary?;
        }
        if (linkState != SETUP) {
            // Re-read while scoring (a new match, a tournament game): fresh
            // names and tournament fields on the last state.
            if (linkState == READY && _lastS != null) {
                // A new dictionary: the client keeps the last one as "prev" and
                // compares (the sea call back looks for a change in "tq").
                var last = _lastS as Dictionary;
                var s = {};
                var keys = last.keys();
                for (var i = 0; i < keys.size(); i++) {
                    s[keys[i]] = last[keys[i]];
                }
                _lastS = s;
                s["na"] = _na;
                s["nb"] = _nb;
                s["tg"] = _tour != null ? _tour["tg"] : null;
                s["tq"] = _tour != null ? _tour["tq"] : null;
                s["tp"] = _tour != null ? _tour["tp"] : null;
                _client.onBlePush(s);
            }
            next();
            return;
        }
        // 3. HELLO, or PAIR right after Find board.
        _hello = true;
        if (!write(BleFrames.encodeHello(_pair, watchId()))) {
            retryLater();
            return;
        }
        startTimer(:reply, REPLY_MS);
    }

    function onCharacteristicWrite(characteristic as BluetoothLowEnergy.Characteristic,
                                   status as BluetoothLowEnergy.Status) as Void {
        _busy = false;
        Diag.log("ble: write status " + status);
        if (linkState != SETUP && linkState != READY) {
            return;
        }
        if (status != BluetoothLowEnergy.STATUS_SUCCESS) {
            if (_hello) {  // HELLO / PAIR did not go out: no State frame will answer it
                _hello = false;
                Diag.error("ble: hello write failed");
                retryLater();
                return;
            }
            fail();  // the client retries the same seq
        }
        next();
    }

    //! State frames: the reply to HELLO / the pending message, or a change
    //! made elsewhere (voice, another watch). A write or Info read they lead
    //! to waits for the link (next()).
    function onCharacteristicChanged(characteristic as BluetoothLowEnergy.Characteristic, value as ByteArray) as Void {
        if (Diag.enabled && value.size() >= 17) {  // the board pushes State every second: log only new acks
            var ack = value[14] | (value[15] << 8);
            if (ack != _loggedAck) {
                _loggedAck = ack;
                Diag.log("ble: state ack " + ack + " result " + value[16]);
            }
        }
        onState(value);
        next();
    }

    private function onState(value as ByteArray) as Void {
        var d = BleFrames.decodeState(value, _na, _nb, _tour);
        if (d == null) {
            return;
        }
        var s = d["s"] as Dictionary;
        _lastS = s;
        // Names and tournament fields live in Info: read it again when a game
        // may have changed them (0-0, game over) or during a tournament.
        // The board pushes State every second (the match clock), so read only
        // when the score, set or winner changed, or INFO_MS after the last read.
        var fresh = (s["a"] == 0 && s["b"] == 0) || s["win"] != null || _tour != null;
        if (!_hello && fresh && linkState == READY && !_needInfo) {
            var key = infoKey(s);
            var now = System.getTimer();
            if (key != _infoKey || now - _infoMs >= INFO_MS || now < _infoMs) {
                _infoKey = key;
                _infoMs = now;
                _needInfo = true;  // read from next(), never on top of a running request
            }
        }
        var result = d["result"] as Number;
        var err = d["error"] as Number;
        if (linkState == SETUP) {
            if (!_hello || (d["ack"] as Number) != BleFrames.HELLO_ACK) {
                return;  // ignore unsolicited State notifications during setup
            }
            _hello = false;
            stopTimer();
            if (result == BleFrames.RESULT_ERROR) {
                // Refused (not paired, pairing closed, too many watches): only
                // the user can fix that, so free the board's connection slot
                // and wait (no rescan); START in the app tries again.
                lastError = BleFrames.errorText(err);
                Diag.error("ble: " + lastError);
                var problem = lastError as String;
                stop();
                lastError = problem;
                _client.onBleProblem(problem);
                return;
            }
            if (_pair) {
                _pair = false;
                Application.Storage.setValue("blePaired", _code);
            }
            linkState = READY;
            lastError = null;
            Diag.log("ble: ready " + BleFrames.boardName(_code));
            _lastCounter = d["counter"] as Number;
            _infoKey = infoKey(s);  // Info was just read in the setup
            _infoMs = System.getTimer();
            _client.onBleReady(s);
            return;
        }
        if (linkState != READY) {
            return;
        }
        var msg = _pending;
        if (msg != null) {
            var seq = msg["seq"];
            // Not while its write still waits for the link: a State frame then
            // cannot answer it (a sync has no seq and takes any frame).
            var isAck = _queued == null &&
                        (!(seq instanceof Number) || (d["ack"] as Number) == BleFrames.seq16(seq as Number));
            if (isAck) {
                _pending = null;
                stopTimer();
                if (result == BleFrames.RESULT_ERROR && err == BleFrames.ERROR_NOT_PAIRED) {
                    var problem = BleFrames.errorText(err);
                    Diag.error("ble: " + problem);
                    stop();
                    lastError = problem;
                    _client.onBleProblem(problem);
                    return;
                }
                _lastCounter = d["counter"] as Number;
                _client.onReceive(200, {"ok" => result != BleFrames.RESULT_ERROR, "dup" => result == BleFrames.RESULT_DUP,
                                        "error" => BleFrames.errorText(err), "s" => s});
                return;
            }
        }
        if ((d["counter"] as Number) != _lastCounter) {
            _lastCounter = d["counter"] as Number;
            _client.onBlePush(s);
        }
    }

    private function infoKey(s as Dictionary) as Number {
        return (s["a"] as Number) + (s["b"] as Number) * 256 + ((s["sa"] as Number) + (s["sb"] as Number)) * 65536 +
               (s["win"] != null ? 0x1000000 : 0);
    }

    function onProfileRegister(uuid as BluetoothLowEnergy.Uuid, status as BluetoothLowEnergy.Status) as Void {
        _registered = status == BluetoothLowEnergy.STATUS_SUCCESS;
    }

    // ---- Helpers ---------------------------------------------------------------------

    private function prepare() as Boolean {
        if (!supported()) {
            lastError = "no bluetooth";
            return false;
        }
        BluetoothLowEnergy.setDelegate(self);
        if (!_registered) {
            try {
                BluetoothLowEnergy.registerProfile({
                    :uuid => BluetoothLowEnergy.stringToUuid(BleFrames.SERVICE),
                    :characteristics => [
                        {:uuid => BluetoothLowEnergy.stringToUuid(BleFrames.INTENT)},
                        {:uuid => BluetoothLowEnergy.stringToUuid(BleFrames.STATE),
                         :descriptors => [BluetoothLowEnergy.cccdUuid()]},
                        {:uuid => BluetoothLowEnergy.stringToUuid(BleFrames.INFO)}
                    ]
                });
                _registered = true;
            } catch (e) {
                lastError = "ble profile";
                Diag.error("ble: profile not registered");
                return false;
            }
        }
        return true;
    }

    private function scan(on as Boolean) as Void {
        try {
            BluetoothLowEnergy.setScanState(on ? BluetoothLowEnergy.SCAN_STATE_SCANNING
                                               : BluetoothLowEnergy.SCAN_STATE_OFF);
        } catch (e) {
            Diag.error("ble: scan");
        }
    }

    private function hasService(r as BluetoothLowEnergy.ScanResult) as Boolean {
        if (_serviceUuid == null) {
            _serviceUuid = BluetoothLowEnergy.stringToUuid(BleFrames.SERVICE);
        }
        var want = _serviceUuid as BluetoothLowEnergy.Uuid;
        var uuids = r.getServiceUuids();
        for (var u = uuids.next(); u != null; u = uuids.next()) {
            if ((u as BluetoothLowEnergy.Uuid).equals(want)) {
                return true;
            }
        }
        return false;
    }

    //! Info read (setup step 2, or fresh names while scoring); waits if the
    //! link is busy. A failed read while scoring keeps the connection.
    private function readInfo() as Void {
        if (_busy) {
            _needInfo = true;
            return;
        }
        _needInfo = false;
        try {
            (_info as BluetoothLowEnergy.Characteristic).requestRead();
            _busy = true;
        } catch (e) {
            if (linkState == SETUP) {
                retryLater();
            } else {
                Diag.error("ble: info read");
            }
        }
    }

    //! One intent / HELLO write with response; false if it could not start.
    private function write(bytes as ByteArray) as Boolean {
        try {
            (_intent as BluetoothLowEnergy.Characteristic).requestWrite(bytes,
                {:writeType => BluetoothLowEnergy.WRITE_TYPE_WITH_RESPONSE});
            _busy = true;
            return true;
        } catch (e) {
            return false;
        }
    }

    //! The link is free: a waiting write first (the client waits for it), then Info.
    private function next() as Void {
        if (_busy || linkState != READY) {
            return;
        }
        var bytes = _queued;
        if (bytes != null) {
            _queued = null;
            if (write(bytes)) {
                startTimer(:reply, REPLY_MS);  // from the write itself
            } else {
                fail();
            }
            return;
        }
        if (_needInfo) {
            readInfo();
        }
    }

    private function clearGatt() as Void {
        _busy = false;
        _needInfo = false;
        _queued = null;
        _infoKey = -1;
    }

    //! The pending message got no answer: tell the client (it retries).
    private function fail() as Void {
        stopTimer();
        _queued = null;
        _busy = false;  // a request that never called back must not block the link
        if (_pending != null) {
            _pending = null;
            _client.onReceive(-1, null);
        }
    }

    private function lost() as Void {
        var hadPending = _pending != null;
        _device = null;
        _intent = null;
        _state = null;
        _info = null;
        _pending = null;
        _hello = false;
        clearGatt();
        if (linkState != IDLE && linkState != FINDING) {
            linkState = SCANNING;
            startTimer(:rescan, RESCAN_MS);
        }
        _client.onBleLost(hadPending);
    }

    private function retryLater() as Void {
        if (_device != null) {
            try {
                BluetoothLowEnergy.unpairDevice(_device as BluetoothLowEnergy.Device);
            } catch (e) {
                // ignore
            }
        }
        lost();
    }

    private function startTimer(what as Symbol, ms as Number) as Void {
        _timer.stop();
        _timerFor = what;
        _timer.start(method(:onTimer), ms, false);
    }

    private function stopTimer() as Void {
        _timer.stop();
        _timerFor = null;
    }

    function onTimer() as Void {
        var what = _timerFor;
        _timerFor = null;
        if (what == :reply) {
            if (_hello) {
                _hello = false;
                Diag.error("ble: no answer to hello");
                retryLater();
            } else {
                fail();
            }
        } else if (what == :rescan) {
            if (linkState == SCANNING) {
                scan(true);
                startTimer(:scanPause, SCAN_MS);
            }
        } else if (what == :connect) {
            if (linkState == CONNECTING) {
                Diag.error("ble: connect timeout");
                retryLater();
            }
        } else if (what == :setup) {
            if (linkState == SETUP) {
                Diag.error("ble: setup timeout");
                retryLater();
            }
        } else if (what == :scanPause) {
            if (linkState == SCANNING) {  // not found in this burst: rest, then again
                scan(false);
                startTimer(:rescan, PAUSE_MS);
            }
        } else if (what == :find) {
            scan(false);
            linkState = IDLE;
            var cb = _onFound;
            _onFound = null;
            if (cb != null) {
                cb.invoke(_found);
            }
        }
    }

    //! This watch's 8-byte id (random, made once, kept on the watch).
    static function watchId() as ByteArray {
        var saved = Application.Storage.getValue("bleId");
        var out = []b;
        if (saved instanceof Array && saved.size() == 8) {
            for (var i = 0; i < 8; i++) {
                out.add(saved[i] as Number);
            }
            return out;
        }
        Math.srand(Time.now().value());
        var list = [] as Array<Number>;
        for (var i = 0; i < 8; i++) {
            var b = Math.rand() % 256;
            list.add(b);
            out.add(b);
        }
        Application.Storage.setValue("bleId", list as Array<Application.Storage.ValueType>);
        return out;
    }
}
