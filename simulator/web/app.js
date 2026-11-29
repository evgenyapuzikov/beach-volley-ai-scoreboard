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
    `screen: ${frame.screen}${frame.banner ? " " + frame.banner : ""}`,
  ];
  $("readout").textContent = parts.join("  ·  ");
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

  document.addEventListener("keydown", (e) => {
    if (e.target.closest("input, select, textarea") || e.ctrlKey || e.metaKey || e.altKey) return;
    switch (e.code) {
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
