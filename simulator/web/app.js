// SPDX-License-Identifier: MIT
// BeachRef simulator page: draws beachref_sim frames as LEDs and sends commands.
"use strict";

const PANEL_MM = { w: 320, h: 160 };   // LYSONLED P5 module
const COLS = 64, ROWS = 32;
const CARD_MM = { w: 85.6, h: 53.98 };  // ISO/IEC 7810 ID-1 (bank card)
const DESIGN_DISTANCE_MM = 8000;        // readability target from CLAUDE.md

const $ = (id) => document.getElementById(id);
const canvas = $("panel");
const ctx = canvas.getContext("2d");

const prefs = {
  mode: "fit",
  pxPerMm: 96 / 25.4,   // CSS reference pixel; replaced by calibration
  viewDistanceCm: 60,
  brightness: 100,
};
let lastFrame = null;
let lastStatusKey = "";
let lastTimeoutsOver = null;  // whistle when a timeout countdown runs out

// ---- Preferences (per viewer, optional) ---------------------------------------
function loadPrefs() {
  try {
    const saved = JSON.parse(localStorage.getItem("beachref.sim.prefs") || "{}");
    Object.assign(prefs, saved);
  } catch (_) { /* private mode etc. */ }
}
function savePrefs() {
  try { localStorage.setItem("beachref.sim.prefs", JSON.stringify(prefs)); } catch (_) {}
}

// ---- Server communication -------------------------------------------------------
async function cmd(body) {
  try {
    const res = await fetch("/api/cmd", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(body),
    });
    const data = await res.json();
    if (!data.ok) toast(`${body.cmd}: ${data.error}`);
    return data;
  } catch (e) {
    toast(`Server unreachable: ${e.message}`);
    return { ok: false };
  }
}

function connect() {
  const es = new EventSource("/api/stream");
  es.onopen = () => setConn("live", "live");
  es.onerror = () => setConn("down", "disconnected — retrying…");
  es.onmessage = (ev) => {
    const frame = JSON.parse(ev.data);
    lastFrame = frame;
    drawFrame();
    showStatus(frame);
    whistleIfTimeUp(frame);
  };
}
function setConn(cls, text) {
  const el = $("conn");
  el.className = "conn " + cls;
  el.textContent = text;
}

let toastTimer = 0;
function toast(msg) {
  const el = $("toast");
  el.textContent = msg;
  el.hidden = false;
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => { el.hidden = true; }, 4000);
}

// ---- Panel drawing -----------------------------------------------------------------
function panelCssWidth() {
  const wrap = $("panelWrap");
  const avail = wrap.clientWidth - 32;
  if (prefs.mode === "physical") return PANEL_MM.w * prefs.pxPerMm;
  if (prefs.mode === "distance") {
    return PANEL_MM.w * prefs.pxPerMm * (prefs.viewDistanceCm * 10) / DESIGN_DISTANCE_MM;
  }
  return Math.max(160, Math.min(avail, 1280));
}

function decode(b64) {
  const bin = atob(b64);
  const out = new Uint8Array(bin.length);
  for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
  return out;
}

function drawFrame() {
  const cssW = panelCssWidth();
  const cssH = cssW * PANEL_MM.h / PANEL_MM.w;
  const dpr = window.devicePixelRatio || 1;
  const w = Math.max(64, Math.round(cssW * dpr));
  const h = Math.round(w / 2);
  if (canvas.width !== w || canvas.height !== h) {
    canvas.width = w;
    canvas.height = h;
  }
  canvas.style.width = `${cssW}px`;
  canvas.style.height = `${cssH}px`;

  ctx.globalCompositeOperation = "source-over";
  ctx.fillStyle = "#050505";
  ctx.fillRect(0, 0, w, h);
  if (!lastFrame) return;

  const px = decode(lastFrame.rgb);
  const pitch = w / COLS;
  const k = prefs.brightness / 100;
  const tiny = pitch < 4;  // far away: LEDs blend into blocks
  const r = pitch * 0.32;  // SMD1921 emitters are much smaller than the 5 mm pitch

  if (!tiny) {
    ctx.fillStyle = "#141414";  // dark LED packages on the black face
    for (let y = 0; y < ROWS; y++) {
      for (let x = 0; x < COLS; x++) {
        ctx.beginPath();
        ctx.arc((x + 0.5) * pitch, (y + 0.5) * pitch, r, 0, Math.PI * 2);
        ctx.fill();
      }
    }
  }

  // Glow first (additive), then the LED cores.
  if (!tiny) {
    ctx.globalCompositeOperation = "lighter";
    for (let i = 0, p = 0; i < COLS * ROWS; i++, p += 3) {
      const R = px[p], G = px[p + 1], B = px[p + 2];
      if (!(R | G | B)) continue;
      const x = (i % COLS + 0.5) * pitch, y = (Math.floor(i / COLS) + 0.5) * pitch;
      const g = ctx.createRadialGradient(x, y, 0, x, y, pitch * 0.9);
      g.addColorStop(0, `rgba(${R},${G},${B},${0.35 * k})`);
      g.addColorStop(1, `rgba(${R},${G},${B},0)`);
      ctx.fillStyle = g;
      ctx.fillRect(x - pitch, y - pitch, pitch * 2, pitch * 2);
    }
    ctx.globalCompositeOperation = "source-over";
  }
  for (let i = 0, p = 0; i < COLS * ROWS; i++, p += 3) {
    const R = px[p], G = px[p + 1], B = px[p + 2];
    if (!(R | G | B)) continue;
    ctx.fillStyle = `rgb(${Math.round(R * k)},${Math.round(G * k)},${Math.round(B * k)})`;
    const cx = i % COLS, cy = Math.floor(i / COLS);
    if (tiny) {
      ctx.fillRect(cx * pitch, cy * pitch, Math.ceil(pitch), Math.ceil(pitch));
    } else {
      ctx.beginPath();
      ctx.arc((cx + 0.5) * pitch, (cy + 0.5) * pitch, r, 0, Math.PI * 2);
      ctx.fill();
    }
  }
}

function updateModeUi() {
  document.querySelectorAll(".modebar [data-mode]").forEach((b) => {
    const on = b.dataset.mode === prefs.mode;
    b.classList.toggle("active", on);
    b.setAttribute("aria-selected", String(on));
  });
  const calib = $("calib");
  calib.hidden = prefs.mode === "fit";
  $("distanceRow").hidden = prefs.mode !== "distance";
  const outline = $("cardOutline");
  outline.style.width = `${CARD_MM.w * prefs.pxPerMm}px`;
  outline.style.height = `${CARD_MM.h * prefs.pxPerMm}px`;
  $("pxPerMm").value = prefs.pxPerMm;
  $("pxPerMmOut").textContent = `${prefs.pxPerMm.toFixed(2)} px/mm`;
  $("viewDistance").value = prefs.viewDistanceCm;
  $("brightness").value = prefs.brightness;

  const cap = $("caption");
  if (prefs.mode === "physical") cap.textContent = "Life size: 320 × 160 mm (calibrate below)";
  else if (prefs.mode === "distance")
    cap.textContent = `As the real panel looks from 8 m, when you sit ${prefs.viewDistanceCm} cm from this screen`;
  else cap.textContent = "320 × 160 mm · 5 mm pitch";
  drawFrame();
}

// ---- Status readout & team buttons ---------------------------------------------------
async function refreshTeams() {
  const res = await cmd({ cmd: "state" });
  if (!res.ok) return;
  for (const t of ["A", "B"]) {
    const team = res.state.teams[t];
    $(`name${t}`).textContent = team.name;
    $(`swatch${t}`).style.background = team.color;
  }
}

function whistleIfTimeUp(frame) {
  const n = frame.timeouts_over ?? 0;
  if (lastTimeoutsOver !== null && n > lastTimeoutsOver && $("voiceSpeak").checked)
    new Audio("/clips/whistle.wav").play().catch(() => {});  // no clips: silent
  lastTimeoutsOver = n;
}

function showStatus(frame) {
  const s = frame.status;
  const key = `${s.teams.A}|${s.teams.B}`;
  if (key !== lastStatusKey) { lastStatusKey = key; refreshTeams(); }
  const serverTeam = s.teams[s.serving.team];
  const server = s.serving.player ? `${s.serving.player} (${serverTeam})` : serverTeam;
  const parts = [
    `${s.teams.A} ${s.score.A} : ${s.score.B} ${s.teams.B}`,
    `set ${s.set_number}, sets ${s.sets_won.A}–${s.sets_won.B}`,
    `serving: ${server}`,
    s.winner ? `winner: ${s.teams[s.winner]}`
      : s.points_until_side_switch == null ? "no side switches" : `switch in ${s.points_until_side_switch}`,
    `left: ${s.teams[s.left_team]}`,
    `to ${s.set_target}, timeouts ${s.timeouts.A}–${s.timeouts.B}`,
    !frame.timeout ? ""
      : frame.timeout.break
        ? `BREAK ${Math.floor(frame.timeout.seconds_left / 60)}:${String(frame.timeout.seconds_left % 60).padStart(2, "0")}`
        : `TIMEOUT ${frame.timeout.seconds_left}s`,
    `screen: ${frame.screen}${frame.banner ? " " + frame.banner : ""}`,
  ];
  $("readout").textContent = parts.filter(Boolean).join("  ·  ");
}

// ---- Voice (server.py --voice): hold to talk, 16 kHz WAV to /api/voice -------------------
const VOICE_RATE = 16000;
const voice = {
  info: null, stream: null, ctx: null, src: null, node: null, chunks: [], rate: 48000,
  recording: false, busy: false, started: 0, timer: 0,
};

async function initVoice() {
  try {
    const res = await fetch("/api/voice");
    if (!res.ok) return;  // server started without --voice
    voice.info = await res.json();
  } catch (_) { return; }
  $("voiceCard").hidden = false;
  if (!navigator.mediaDevices || !window.isSecureContext) {
    $("talk").disabled = true;
    $("voiceHint").textContent = "The microphone needs HTTPS (or localhost).";
    return;
  }
  const talk = $("talk");
  talk.addEventListener("pointerdown", (e) => {
    e.preventDefault();
    talk.setPointerCapture(e.pointerId);
    startTalk();
  });
  talk.addEventListener("pointerup", stopTalk);
  talk.addEventListener("pointercancel", stopTalk);
  talk.addEventListener("contextmenu", (e) => e.preventDefault());
}

async function startTalk() {
  if (voice.recording || voice.busy) return;
  voice.recording = true;
  if (window.speechSynthesis) speechSynthesis.cancel();
  try {
    if (!voice.stream) {
      voice.stream = await navigator.mediaDevices.getUserMedia({
        audio: { channelCount: 1, echoCancellation: true, noiseSuppression: true, autoGainControl: true },
      });
    }
    voice.ctx = voice.ctx || new (window.AudioContext || window.webkitAudioContext)();
    await voice.ctx.resume();
  } catch (e) {
    voice.recording = false;
    logVoice("err", `Microphone not available: ${e.message}`);
    return;
  }
  if (!voice.recording) return;  // released while the permission prompt was open
  voice.rate = voice.ctx.sampleRate;
  voice.chunks = [];
  voice.src = voice.ctx.createMediaStreamSource(voice.stream);
  // ScriptProcessor is deprecated but works everywhere without a separate worklet file.
  voice.node = voice.ctx.createScriptProcessor(4096, 1, 1);
  voice.node.onaudioprocess = (ev) => {
    if (voice.recording) voice.chunks.push(new Float32Array(ev.inputBuffer.getChannelData(0)));
  };
  voice.src.connect(voice.node);
  voice.node.connect(voice.ctx.destination);  // outputs silence; needed for processing to run
  voice.started = performance.now();
  $("talk").classList.add("rec");
  $("talkLabel").textContent = "Listening… release to send";
  voice.timer = setTimeout(stopTalk, (voice.info.max_seconds || 6) * 1000);
}

async function stopTalk() {
  if (!voice.recording) return;
  voice.recording = false;
  clearTimeout(voice.timer);
  $("talk").classList.remove("rec");
  $("talkLabel").textContent = "Hold to talk";
  if (!voice.node) return;
  voice.src.disconnect();
  voice.node.disconnect();
  voice.node = null;
  if (performance.now() - voice.started < 300) {
    logVoice("err", "Too short: keep holding while you speak.");
    return;
  }
  const wav = encodeWav(resample(voice.chunks, voice.rate, VOICE_RATE), VOICE_RATE);
  voice.busy = true;
  $("talk").classList.add("busy");
  $("talkLabel").textContent = "Thinking…";
  try {
    const res = await fetch("/api/voice", { method: "POST", headers: { "Content-Type": "audio/wav" }, body: wav });
    const data = await res.json().catch(() => ({ ok: false, error: `HTTP ${res.status}` }));
    showVoiceResult(data);
  } catch (e) {
    logVoice("err", `Server unreachable: ${e.message}`);
  } finally {
    voice.busy = false;
    $("talk").classList.remove("busy");
    $("talkLabel").textContent = "Hold to talk";
  }
}

function resample(chunks, from, to) {
  let n = 0;
  for (const c of chunks) n += c.length;
  const input = new Float32Array(n);
  let o = 0;
  for (const c of chunks) { input.set(c, o); o += c.length; }
  if (from === to) return input;
  const ratio = from / to;
  const out = new Float32Array(Math.floor(n / ratio));
  for (let i = 0; i < out.length; i++) {  // average each source window: a simple low-pass
    const a = Math.floor(i * ratio), b = Math.min(n, Math.floor((i + 1) * ratio));
    let sum = 0;
    for (let j = a; j < b; j++) sum += input[j];
    out[i] = b > a ? sum / (b - a) : input[a] || 0;
  }
  return out;
}

function encodeWav(samples, rate) {
  const buf = new ArrayBuffer(44 + samples.length * 2);
  const v = new DataView(buf);
  const str = (off, s) => { for (let i = 0; i < s.length; i++) v.setUint8(off + i, s.charCodeAt(i)); };
  str(0, "RIFF"); v.setUint32(4, 36 + samples.length * 2, true); str(8, "WAVE");
  str(12, "fmt "); v.setUint32(16, 16, true); v.setUint16(20, 1, true); v.setUint16(22, 1, true);
  v.setUint32(24, rate, true); v.setUint32(28, rate * 2, true); v.setUint16(32, 2, true); v.setUint16(34, 16, true);
  str(36, "data"); v.setUint32(40, samples.length * 2, true);
  for (let i = 0; i < samples.length; i++) {
    const x = Math.max(-1, Math.min(1, samples[i]));
    v.setInt16(44 + i * 2, x < 0 ? x * 0x8000 : x * 0x7fff, true);
  }
  return new Blob([buf], { type: "audio/wav" });
}

function logVoice(cls, text) {
  const log = $("voiceLog");
  const hint = $("voiceHint");
  if (hint) hint.remove();
  const p = document.createElement("p");
  p.className = cls;
  p.textContent = text;
  log.prepend(p);
  while (log.children.length > 9) log.lastChild.remove();
}

function showVoiceResult(d) {
  if (!d.ok) { logVoice("err", d.error || "Voice request failed"); return; }
  const via = d.path === "local" ? `local command ${d.command}${d.tool ? " → " + d.tool : ""}`
    : d.path === "llm" ? `AI referee${d.tools && d.tools.length ? " → " + d.tools.map((t) => t.name).join(", ") : ""}`
    : d.limit ? "AI referee daily limit reached" : "not understood";
  // Newest first: the log reads top-down as heard, reply, how.
  logVoice("meta", `${via} · ${d.ms} ms`);
  logVoice("ref", `Ref: ${d.text || "(silent)"}`);
  if (d.heard) logVoice("you", `Heard: “${d.heard}”`);
  if (d.note) toast(d.note);
  if (!$("voiceSpeak").checked || !d.text) return;
  if (d.clips && d.clips.length && d.clips_available) playClips(d.clips);
  else speak(d.text);
}

async function playClips(ids) {
  for (const id of ids) {
    const a = new Audio(`/clips/${id}.wav`);
    try {
      await a.play();
      await new Promise((done) => { a.onended = done; a.onerror = done; });
    } catch (_) { return; }
  }
}

function speak(text) {
  if (!window.speechSynthesis) return;
  const u = new SpeechSynthesisUtterance(text);
  u.lang = "en-US";
  u.rate = 1.05;
  speechSynthesis.speak(u);
}

// ---- Wiring -----------------------------------------------------------------------------
function point(team, ace = false) {
  cmd({ cmd: "add_point", team, reason: ace ? "ace" : $("reason").value });
}
function doReset() {
  if (confirm("Reset the match to 0-0?")) cmd({ cmd: "reset_match" });
}
function cycleMode() {
  const modes = ["fit", "physical", "distance"];
  prefs.mode = modes[(modes.indexOf(prefs.mode) + 1) % modes.length];
  savePrefs();
  updateModeUi();
}

function wire() {
  $("pointA").onclick = () => point("A");
  $("pointB").onclick = () => point("B");
  $("undo").onclick = () => cmd({ cmd: "undo_last_point" });
  // Timeouts by board side, like the voice commands.
  const sideTeam = (side) => {
    const left = lastFrame ? lastFrame.status.left_team : "A";
    return side === "left" ? left : left === "A" ? "B" : "A";
  };
  $("timeoutL").onclick = () => cmd({ cmd: "start_timeout", team: sideTeam("left") });
  $("timeoutR").onclick = () => cmd({ cmd: "start_timeout", team: sideTeam("right") });
  $("timeoutEnd").onclick = () => cmd({ cmd: "end_timeout" });
  $("timerStart").onclick = () => cmd({ cmd: "start_timer", seconds: Number($("timerLen").value) });
  $("timerStop").onclick = () => cmd({ cmd: "stop_timer" });
  $("swap").onclick = () => cmd({ cmd: "swap_sides" });
  $("reset").onclick = doReset;
  $("boot").onclick = () => cmd({ cmd: "boot", text: $("bootText").value, seconds: 8 });

  document.querySelectorAll(".modebar [data-mode]").forEach((b) => {
    b.onclick = () => { prefs.mode = b.dataset.mode; savePrefs(); updateModeUi(); };
  });
  $("pxPerMm").oninput = (e) => { prefs.pxPerMm = Number(e.target.value); savePrefs(); updateModeUi(); };
  $("viewDistance").oninput = (e) => {
    const v = Number(e.target.value);
    if (v >= 20 && v <= 300) { prefs.viewDistanceCm = v; savePrefs(); updateModeUi(); }
  };
  $("brightness").oninput = (e) => { prefs.brightness = Number(e.target.value); savePrefs(); drawFrame(); };

  const sendDevice = () => cmd({
    cmd: "set_device", wifi: $("wifi").value, listening: $("listening").checked, error: $("error").checked,
  });
  const sendClimate = () => {
    $("tempLabel").textContent = `${$("temp").value} °C`;
    $("humLabel").textContent = `${$("hum").value} %`;
    return cmd($("climateOn").checked
      ? { cmd: "set_climate", temperature_c: Number($("temp").value), humidity_pct: Number($("hum").value) }
      : { cmd: "set_climate" });
  };
  $("climateOn").onchange = sendClimate;
  $("temp").oninput = sendClimate;
  $("hum").oninput = sendClimate;
  $("showClimate").onclick = () => cmd({ cmd: "show_climate" });
  $("wifi").onchange = sendDevice;
  $("listening").onchange = sendDevice;
  $("error").onchange = sendDevice;

  $("matchForm").onsubmit = async (e) => {
    e.preventDefault();
    const f = new FormData(e.target);
    const players = (v) => String(v || "").split(",").map((s) => s.trim()).filter(Boolean);
    const res = await cmd({
      cmd: "start_match",
      team_a_name: f.get("team_a_name"), team_a_players: players(f.get("team_a_players")),
      team_a_color: f.get("team_a_color"),
      team_b_name: f.get("team_b_name"), team_b_players: players(f.get("team_b_players")),
      team_b_color: f.get("team_b_color"),
      players_per_team: Number(f.get("players_per_team")),
      win_points: Number(f.get("win_points")), best_of_sets: Number(f.get("best_of_sets")),
      point_cap: Number(f.get("point_cap")), deciding_set_point_cap: Number(f.get("deciding_set_point_cap")),
      first_server_team: f.get("first_server_team"), win_by_two: f.get("win_by_two") === "on",
      auto_swap_sides: f.get("auto_swap_sides") === "on",
      ...(f.get("side_switch_interval") === "" ? {} : { side_switch_interval: Number(f.get("side_switch_interval")) }),
    });
    if (res.ok) refreshTeams();
  };

  document.querySelectorAll("[data-json]").forEach((b) => {
    b.onclick = async () => {
      const res = await cmd({ cmd: b.dataset.json });
      if (res.ok) $("json").textContent = JSON.stringify(res[b.dataset.json] ?? res.status, null, 2);
    };
  });

  document.addEventListener("keyup", (e) => {
    if (e.code === "Space" && voice.recording) { e.preventDefault(); stopTalk(); }
  });
  document.addEventListener("keydown", (e) => {
    if (e.target.closest("input, select, textarea") || e.ctrlKey || e.metaKey || e.altKey) return;
    switch (e.code) {
      case "Space":
        if (!voice.info || $("talk").disabled) return;
        // A focused button would also be "clicked" by the space bar (e.g. +1 for a team).
        if (document.activeElement && document.activeElement.tagName === "BUTTON") document.activeElement.blur();
        if (!e.repeat) startTalk();
        break;
      case "Digit1": case "Numpad1": point("A", e.shiftKey); break;
      case "Digit2": case "Numpad2": point("B", e.shiftKey); break;
      case "KeyZ": cmd({ cmd: "undo_last_point" }); break;
      case "KeyS": cmd({ cmd: "swap_sides" }); break;
      case "KeyR": doReset(); break;
      case "KeyB": $("boot").click(); break;
      case "KeyM": cycleMode(); break;
      default: return;
    }
    e.preventDefault();
  });

  window.addEventListener("resize", drawFrame);
}

loadPrefs();
wire();
updateModeUi();
connect();
initVoice();
