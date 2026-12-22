// SPDX-License-Identifier: MIT
// BeachRef admin SPA. Talks to /api/v1 (docs/rest_api.md): the ESP32 serves
// it at /, the simulator mock at /admin/. No dependencies.
"use strict";

const API = "/api/v1";
const $ = (id) => document.getElementById(id);
const esc = (s) => String(s).replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
let reason = "normal";
let teamsKey = "";

// ---- API with PIN handling ----------------------------------------------------------
async function api(method, path, body, retried) {
  const opt = { method, credentials: "same-origin", headers: {} };
  if (method !== "GET" && method !== "HEAD") opt.headers["Content-Type"] = "application/json";
  if (body !== undefined) {
    opt.body = JSON.stringify(body);
  }
  let res;
  try {
    res = await fetch(API + path, opt);
  } catch (e) {
    toast("Board unreachable");
    throw e;
  }
  const data = await res.json().catch(() => ({ ok: false, error: res.statusText }));
  if (res.status === 401 && !retried && (await login())) return api(method, path, body, true);
  if (!data.ok) {
    if (res.status !== 401) toast(data.error || "Failed");
    const err = new Error(data.error);
    err.status = res.status;
    throw err;
  }
  return data;
}
const tryApi = (...a) => api(...a).catch(() => null);

let loginOpen = null;  // one dialog for all requests that need the PIN at once
function login() {
  if (!loginOpen) loginOpen = askPin().finally(() => { loginOpen = null; });
  return loginOpen;
}
function askPin() {
  const dlg = $("login");
  $("loginPin").value = "";
  $("loginErr").textContent = "";
  dlg.showModal();
  return new Promise((resolve) => {
    $("loginForm").onsubmit = async (e) => {
      if (e.submitter && e.submitter.value === "cancel") return resolve(false);
      e.preventDefault();
      let res;
      try {
        res = await fetch(API + "/auth/login", {
          method: "POST", credentials: "same-origin", headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ pin: $("loginPin").value }),
        });
      } catch (err) {
        $("loginErr").textContent = "Board unreachable, try again";
        return;
      }
      const data = await res.json().catch(() => ({}));
      if (res.ok) {
        dlg.close();
        resolve(true);
      } else {
        $("loginErr").textContent = data.error || "Wrong PIN";
        $("loginPin").select();
      }
    };
    dlg.onclose = () => resolve(false);
  });
}

let toastTimer = 0;
function toast(msg) {
  const t = $("toast");
  t.textContent = msg;
  t.hidden = false;
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => { t.hidden = true; }, 3000);
}

// ---- Tabs -------------------------------------------------------------------------------
const loaders = { players: loadPlayers, tourney: loadTourney, history: loadHistory, settings: loadSettings };
function showTab(name, section) {
  document.querySelectorAll(".tab").forEach((t) => t.classList.toggle("active", t.id === "tab-" + name));
  document.querySelectorAll(".tabs button").forEach((b) => b.classList.toggle("active", b.dataset.tab === name));
  if (loaders[name]) loaders[name]();
  if (section) {
    const s = $("sec-" + section);
    s.open = true;
    s.scrollIntoView({ behavior: "smooth" });
  }
}

// ---- Score --------------------------------------------------------------------------------
function showStatus(s) {
  $("ptsA").textContent = s.score.A;
  $("ptsB").textContent = s.score.B;
  const multi = s.sets_won.A + s.sets_won.B > 0 || s.set_number > 1;
  $("setsA").textContent = multi ? `sets ${s.sets_won.A}` : "";
  $("setsB").textContent = multi ? `sets ${s.sets_won.B}` : "";
  $("setNo").textContent = `Set ${s.set_number}`;
  $("clockInfo").textContent = s.winner ? "final"
    : s.points_until_side_switch == null ? "no switches" : `switch in ${s.points_until_side_switch}`;
  const team = s.teams[s.serving.team];
  $("serving").textContent = s.winner
    ? `${s.teams[s.winner]} win the match`
    : `Serving: ${s.serving.player ? s.serving.player + " (" + team + ")" : team}`;
  const key = s.teams.A + "|" + s.teams.B;
  if (key !== teamsKey) {
    teamsKey = key;
    for (const t of ["A", "B"]) {
      $("name" + t).textContent = s.teams[t];
      $("btn" + t).textContent = s.teams[t];
    }
    tryApi("GET", "/match").then((r) => {
      if (!r) return;
      document.documentElement.style.setProperty("--a", r.match.teams.A.color);
      document.documentElement.style.setProperty("--b", r.match.teams.B.color);
    });
  }
}

// Box climate (SHTC3 inside the enclosure, so hotter than the air on court).
async function loadClimate() {
  const r = await tryApi("GET", "/status");
  if (r && r.status) showStatus(r.status);
  const c = r && r.climate;
  const el = $("climate");
  el.hidden = !c;
  if (!c) return;
  const dim = c.brightness_scale < 0.99 ? ` · panel dimmed to ${Math.round(c.brightness_scale * 100)} %` : "";
  el.textContent = `Inside the box ${Math.round(c.temperature_c)} °C · ${Math.round(c.humidity_pct)} % RH${dim}`;
  el.classList.toggle("hot", c.overheated || c.brightness_scale < 0.99);
}

function connect() {
  const es = new EventSource(API + "/events");
  es.onopen = () => $("live").classList.add("on");
  es.onerror = () => {
    $("live").classList.remove("on");
    if (es.readyState === EventSource.CLOSED) {
      es.close();
      setTimeout(connect, 5000);
    }
  };
  es.onmessage = (ev) => {
    showStatus(JSON.parse(ev.data).status);
    if ($("tab-tourney").classList.contains("active")) loadTourneySoon();
  };
}

const act = async (path, body) => {
  const r = await tryApi("POST", "/match/" + path, body || {});
  if (r && r.status) showStatus(r.status);
  return r;
};

function splitNames(v) {
  return String(v || "").split(",").map((s) => s.trim()).filter(Boolean);
}

// ---- Players & history ----------------------------------------------------------------------
async function loadPlayers() {
  const r = await tryApi("GET", "/players");
  if (!r) return;
  const ul = $("players");
  ul.innerHTML = r.players.length ? "" : '<li class="empty">No players yet</li>';
  $("playerNames").innerHTML = "";
  for (const p of r.players) {
    const li = document.createElement("li");
    li.innerHTML = `<div><b>${esc(p.name)}</b><div class="meta">${p.matches_played} played · ${p.matches_won} won</div></div>
      <div><button data-act="rename">Rename</button> <button class="danger" data-act="delete">Delete</button></div>`;
    li.querySelector('[data-act="rename"]').onclick = async () => {
      const name = prompt("New name", p.name);
      if (name && (await tryApi("PUT", "/players/" + p.id, { name }))) loadPlayers();
    };
    li.querySelector('[data-act="delete"]').onclick = async () => {
      if (confirm(`Delete ${p.name}?`) && (await tryApi("DELETE", "/players/" + p.id))) loadPlayers();
    };
    ul.append(li);
    const opt = document.createElement("option");
    opt.value = p.name;
    $("playerNames").append(opt);
  }
}

function fmtDuration(ms) {
  const m = Math.round(ms / 60000);
  return m >= 60 ? `${Math.floor(m / 60)} h ${m % 60} min` : `${m} min`;
}

async function loadHistory() {
  const r = await tryApi("GET", "/history");
  if (!r) return;
  const ul = $("history");
  ul.innerHTML = r.history.length ? "" : '<li class="empty">No finished matches yet</li>';
  for (const m of r.history) {
    const when = m.finished_at ? new Date(m.finished_at * 1000).toLocaleString() : "";
    const li = document.createElement("li");
    if (m.type === "tournament") {
      // One entry per tournament: the standings, then games played.
      const places = m.standings.map((s) => `${s.place}. ${esc(s.name)} ${s.wins}W ${sign(s.diff)}`).join(" · ");
      const games = m.played === m.total ? `${m.total} games` : `ended after ${m.played} of ${m.total} games`;
      const kind = m.format === "rounds" ? "4 players" : "Tunis, 5 players";
      li.innerHTML = `<div><b>Tournament</b> (${kind}): ${places}
        <div class="meta">${esc(games)} · ${esc(when)}</div></div>`;
    } else {
      const sets = m.sets.map((s) => `${s.score.A}-${s.score.B}`).join(", ");
      li.innerHTML = `<div><b>${esc(m.teams[m.winner].name)}</b> beat ${esc(m.teams[m.winner === "A" ? "B" : "A"].name)}
        <div class="meta">${esc(sets)} · ${fmtDuration(m.duration_ms)} · ${esc(when)}</div></div>`;
    }
    ul.append(li);
  }
}

// ---- Tournament (docs/tournament.md) ----------------------------------------------------------------
let tour = null;
let tourTimer = 0;
const loadTourneySoon = () => { clearTimeout(tourTimer); tourTimer = setTimeout(loadTourney, 400); };
const sign = (n) => (n > 0 ? "+" + n : String(n));

function tourNameInputs() {
  const n = $("tourForm").format.value === "rounds" ? 4 : 5;
  $("tourRoundsRow").hidden = n !== 4;
  const box = $("tourNames");
  const old = [...box.querySelectorAll("input")].map((i) => i.value);
  box.innerHTML = "";
  for (let i = 0; i < n; i++) {
    box.insertAdjacentHTML("beforeend", `<label>Player ${i + 1} <input maxlength="8" pattern="[A-Za-z0-9 .\\-]+" required
      list="playerNames" value="${esc(old[i] || "")}"></label>`);
  }
}

async function loadTourney() {
  const r = await tryApi("GET", "/tournament");
  if (!r) return;
  tour = r.tournament;
  const on = tour.phase !== "none";
  $("tourForm").hidden = on;
  $("tourOn").hidden = !on;
  if (!on) {
    if (!$("tourNames").children.length) tourNameInputs();
    loadPlayers();
    return;
  }
  const nm = (p) => `${p} ${esc(tour.names[p - 1])}`;
  const pr = (a) => `${nm(a[0])} + ${nm(a[1])}`;
  const p = tour.pairing;
  let next;
  if (!p) {
    next = `<b>Tournament over</b>${tour.played < tour.total ? ` <span class="hint">(${tour.played} of ${tour.total} games)</span>` : ""}`;
  } else {
    next = `<div><b>Game ${p.game}</b>${tour.phase === "playing" ? " · playing now" : " · next"}</div>
      <div>Left: ${pr(p.left)}</div><div>Right: ${pr(p.right)}</div>
      <div class="hint">Serves: ${nm(p.server)}${p.sits ? ` · sits out: ${nm(p.sits)}` : ""}</div>`;
    if (tour.phase === "waiting") next += `<div class="row"><button class="primary" id="tourGo">Next game</button></div>`;
  }
  $("tourNext").innerHTML = next;
  if ($("tourGo")) $("tourGo").onclick = async () => { if (await tryApi("POST", "/tournament/next", {})) { loadTourney(); showTab("score"); } };

  let t = "<tr><th>#</th><th>Player</th><th>W</th><th>+/-</th><th>G</th></tr>";
  for (const s of tour.standings)
    t += `<tr><td>${s.place}</td><td>${nm(s.player)}</td><td>${s.wins}</td><td>${sign(s.diff)}</td><td>${s.played}</td></tr>`;
  $("tourTable").innerHTML = t;
  $("tourProgress").textContent = `${tour.played} of ${tour.total} played`;

  // The players' spreadsheet: a row per player, a column per game, each cell
  // that player's difference (sat out: "-"), the score under each column.
  const place = {};
  for (const s of tour.standings) place[s.player] = s;
  let g = "<tr><th></th>" + tour.games.map((x) => `<th>${x.number}</th>`).join("") + "<th>W</th><th>+/-</th><th>#</th></tr>";
  tour.names.forEach((name, i) => {
    const p = i + 1;
    g += `<tr><th>${p} ${esc(name)}</th>`;
    for (const x of tour.games) {
      const side = x.pairs[0].includes(p) ? 0 : x.pairs[1].includes(p) ? 1 : -1;
      const d = x.diffs[i];
      const cls = side < 0 ? "out" : !x.played ? "" : d > 0 ? "won" : "lost";
      g += `<td class="${cls}">${side < 0 ? "-" : x.played ? sign(d) : ""}</td>`;
    }
    g += `<td>${place[p].wins}</td><td>${sign(place[p].diff)}</td><td>${place[p].place}</td></tr>`;
  });
  g += "<tr><th>score</th>" + tour.games.map((x) => `<td>${x.played ? x.score[0] + ":" + x.score[1] : ""}</td>`).join("") +
    "<td></td><td></td><td></td></tr>";
  $("tourGrid").innerHTML = g;

  const ul = $("tourGames");
  ul.innerHTML = "";
  for (const g of tour.games) {
    const cur = p && g.number === p.game;
    const li = document.createElement("li");
    const score = g.played ? `<b>${g.score[0]}:${g.score[1]}</b>` : cur && tour.phase === "playing" ? "playing" : "";
    li.innerHTML = `<div>${g.number}. ${pr(g.pairs[0])} <i>v</i> ${pr(g.pairs[1])} ${score}
      <div class="meta">${g.sits ? "sits out: " + nm(g.sits) : ""}${cur && !g.played ? (g.sits ? " · " : "") + "next" : ""}</div></div>
      <div>${!g.played && !cur && tour.phase === "waiting" ? '<button data-act="next">Play next</button> ' : ""}${
        cur && tour.phase === "playing" ? "" : '<button data-act="edit">Edit</button>'}</div>`;
    const nb = li.querySelector('[data-act="next"]');
    if (nb) nb.onclick = async () => { if (await tryApi("POST", "/tournament/order", { game: g.number })) loadTourney(); };
    const eb = li.querySelector('[data-act="edit"]');
    if (eb) eb.onclick = async () => {
      const v = prompt(`Game ${g.number}: ${tour.names[g.pairs[0][0] - 1]}+${tour.names[g.pairs[0][1] - 1]} : ${
        tour.names[g.pairs[1][0] - 1]}+${tour.names[g.pairs[1][1] - 1]}\nScore like 11:7, or empty = not played`,
        g.played ? `${g.score[0]}:${g.score[1]}` : "");
      if (v === null) return;
      const m = v.trim().match(/^(\d+)\s*[:\-]\s*(\d+)$/);
      if (v.trim() && !m) return toast("Score like 11:7");
      const body = m ? { score: [Number(m[1]), Number(m[2])] } : { unplayed: true };
      if (await tryApi("PUT", "/tournament/games/" + g.number, body)) loadTourney();
    };
    ul.append(li);
  }
}

// ---- Settings ---------------------------------------------------------------------------------
function fillSelect(sel, values, labels) {
  sel.innerHTML = values.map((v) => `<option value="${esc(v)}">${esc((labels && labels[v]) || v)}</option>`).join("");
}

function bindRange(form, name, out, fmt) {
  const input = form.elements[name];
  const show = () => { $(out).textContent = fmt(input.value); };
  input.oninput = show;
  show();
}

let savedSettings = {};  // as loaded: only changes are sent back
async function loadSettings() {
  const auth = await tryApi("GET", "/auth");
  if (auth) $("curPinRow").hidden = !auth.pin_set;
  const opts = await tryApi("GET", "/options");
  const r = await tryApi("GET", "/settings");
  if (!opts || !r) return;
  const f = $("settingsForm");
  fillSelect(f.elements.persona, opts.personas);
  fillSelect(f.elements.digit_font, opts.digit_fonts || [], { varsity: "Varsity (block)", classic: "Classic" });
  fillSelect(f.elements.digit_style, opts.digit_styles || [], {
    bevel_3d: "3D: bevel + shadow", bevel: "Bevel", gradient: "Gradient", shadow: "Shadow", flat: "Flat",
  });
  savedSettings = r.settings;
  for (const [k, v] of Object.entries(r.settings)) if (f.elements[k]) f.elements[k].value = v;
  bindRange(f, "speech_rate", "rateOut", (v) => `${Number(v).toFixed(1)}×`);
  bindRange(f, "volume", "volOut", (v) => `${v}%`);
  bindRange(f, "brightness_day", "dayOut", (v) => `${v}%`);
  bindRange(f, "brightness_sunset", "sunOut", (v) => `${v}%`);

  fillSelect($("llmForm").elements.provider, opts.providers, {
    gemini: "Google Gemini", openrouter: "OpenRouter", openrouter_audio: "OpenRouter (hears audio)", openai: "OpenAI (ChatGPT)", anthropic: "Anthropic (Claude)", groq: "Groq",
  });
  await loadLlm();
  loadWifi();
  loadWatches();
  $("watchUrl").textContent = location.origin + "/watch";
  const wt = await tryApi("GET", "/watch");
  if (wt) $("watchForm").elements.token.placeholder = wt.token_set ? "•••••••• (set — type to replace)" : "not set";
}

async function loadLlm() {
  const llm = await tryApi("GET", "/llm");
  if (!llm) return;
  const f = $("llmForm").elements;
  f.provider.onchange = () => { f.model.value = ""; };  // that provider's default
  f.provider.value = llm.provider;
  f.model.value = llm.model;
  f.api_key.value = "";
  f.api_key.placeholder = llm.api_key_set ? "•••••••• (set — type to replace)" : "not set";
}

async function loadWifi() {
  const w = await tryApi("GET", "/wifi");
  if (!w) return;
  $("wifiStatus").textContent = w.status.connected_ssid
    ? `Connected to ${w.status.connected_ssid} · ${w.status.ip} · ${w.status.hostname}`
    : `Access point mode · ${w.status.ip}`;
  const ul = $("wifiSaved");
  ul.innerHTML = w.networks.length ? "" : '<li class="empty">No saved networks</li>';
  for (const n of w.networks) {
    const li = document.createElement("li");
    li.innerHTML = `<div><b>${esc(n.ssid)}</b><div class="meta">priority ${n.priority} · ${n.has_password ? "password saved" : "open"}</div></div>
      <button class="danger">Forget</button>`;
    li.querySelector("button").onclick = async () => {
      if (await tryApi("DELETE", "/wifi/networks/" + encodeURIComponent(n.ssid))) loadWifi();
    };
    ul.append(li);
  }
}

// ---- Bluetooth watches (docs/watch_ble.md) -----------------------------------------------------
let bleTimer = 0;
async function loadWatches() {
  const r = await tryApi("GET", "/watches");
  if (!r) return;
  $("bleBoard").textContent = r.board;
  let left = r.pairing.open ? r.pairing.seconds_left : 0;
  const tick = () => {
    $("bleState").textContent = left > 0 ? `Pairing open · ${Math.floor(left / 60)}:${String(left % 60).padStart(2, "0")}` : "";
    $("blePair").textContent = left > 0 ? "Stop pairing" : "Pair a watch";
    if (left-- <= 0) clearInterval(bleTimer);
  };
  clearInterval(bleTimer);
  tick();
  if (left > 0) bleTimer = setInterval(tick, 1000);
  $("blePair").onclick = async () => {
    if (await tryApi(r.pairing.open && left > 0 ? "DELETE" : "POST", "/watches/pair", {})) loadWatches();
  };
  const ul = $("bleWatches");
  ul.innerHTML = r.watches.length ? "" : '<li class="empty">No paired watches</li>';
  for (const w of r.watches) {
    const seen = w.connected ? "connected" : w.last_seen ? "last seen " + new Date(w.last_seen * 1000).toLocaleString() : "not seen yet";
    const li = document.createElement("li");
    li.innerHTML = `<div><b>${esc(w.id.replace(/^ble-/, "").slice(-6))}</b><div class="meta">${esc(seen)}</div></div>
      <button class="danger">Forget</button>`;
    li.querySelector("button").onclick = async () => {
      if (confirm("Forget this watch? It must pair again to score.") && (await tryApi("DELETE", "/watches/" + w.id))) loadWatches();
    };
    ul.append(li);
  }
}

// ---- Board view: the panel's picture, polled while open (GET /frame) -----------------------------
let frameSeq = 0;
let frameTimer = 0;
let frameBusy = false;  // one request at a time (toggle / visibility can call again)
function drawLeds(f) {
  const cv = $("led");
  const ctx = cv.getContext("2d");
  const px = atob(f.rgb);
  const pitch = cv.width / f.width;
  const r = pitch * 0.42;
  ctx.fillStyle = "#000";
  ctx.fillRect(0, 0, cv.width, cv.height);
  for (let y = 0; y < f.height; y++) {
    for (let x = 0; x < f.width; x++) {
      const i = (y * f.width + x) * 3;
      const R = px.charCodeAt(i), G = px.charCodeAt(i + 1), B = px.charCodeAt(i + 2);
      ctx.fillStyle = R | G | B ? `rgb(${R},${G},${B})` : "#161616";  // dark LED packages
      ctx.beginPath();
      ctx.arc((x + 0.5) * pitch, (y + 0.5) * pitch, r, 0, 6.2832);
      ctx.fill();
    }
  }
  $("ledInfo").textContent = f.brightness == null ? "" : `Panel brightness ${Math.round(f.brightness * 100)} % (shown at full)`;
}
async function pollFrame() {
  clearTimeout(frameTimer);
  if (frameBusy || !$("boardView").open || document.hidden) return;
  frameBusy = true;
  try {
    const res = await fetch(`${API}/frame?since=${frameSeq}`, { credentials: "same-origin" });
    const f = await res.json();
    if (res.status === 404) {
      $("ledInfo").textContent = "This board has no board view.";
      return;
    }
    if (f.ok && !f.unchanged) {
      frameSeq = f.seq;
      drawLeds(f);
    }
  } catch (e) {
    $("ledInfo").textContent = "Board unreachable";
  } finally {
    frameBusy = false;
  }
  frameTimer = setTimeout(pollFrame, 250);
}

// ---- Debug (PIN): version, last restart, memory, crash, log (GET /debug) ---------------------
async function loadDebug() {
  const r = await tryApi("GET", "/debug");
  if (!r) return;
  const i = r.info || {};
  const rows = [["Version", i.version], ["ESP-IDF", i.idf], ["Built", i.built],
    ["Up", i.uptime_s == null ? null : fmtDuration(i.uptime_s * 1000)], ["Last restart", i.reset_reason]];
  if (i.heap) {
    const kb = (n) => `${Math.round(n / 1024)} KB`;
    rows.push(["Internal RAM free", `${kb(i.heap.internal_free)} (lowest ${kb(i.heap.internal_min_free)}, largest block ${kb(i.heap.internal_largest)})`]);
    rows.push(["PSRAM free", kb(i.heap.psram_free)]);
  }
  const hw = i.hardware || {};
  if (hw.i2c) rows.push(["I2C devices", hw.i2c.length ? hw.i2c.join(" ") : "none"]);
  if (hw.audio != null) rows.push(["Audio", hw.audio ? "ready" : "not working (see the log)"]);
  if (hw.climate_sensor != null) rows.push(["Climate sensor", hw.climate_sensor ? "reading" : "no reading"]);
  if (hw.clock_chip) rows.push(["Clock chip", hw.clock_chip]);
  $("dbgAudio").hidden = !hw.audio;
  $("dbgInfo").innerHTML = rows.filter((x) => x[1] != null).map(([k, v]) => `<dt>${esc(k)}</dt><dd>${esc(v)}</dd>`).join("");
  const c = i.crash;
  $("dbgCrash").hidden = !c;
  if (c) {
    $("dbgCrashText").textContent = `Crash in task ${c.task || "?"}${c.reason ? ": " + c.reason : ""}` +
      (c.pc ? ` at ${c.pc}` : "") + (c.backtrace ? `. Backtrace: ${c.backtrace.join(" ")}` : "");
  }
  const log = $("dbgLog");
  const atEnd = log.scrollTop + log.clientHeight >= log.scrollHeight - 4;
  log.textContent = r.log || "";
  if (atEnd) log.scrollTop = log.scrollHeight;
}

// Audio check: POST /debug/sound, GET /debug/mic (a WAV file, not JSON).
async function recordMic(sound) {
  const q = `/debug/mic?seconds=3${sound ? "&sound=" + sound : ""}`;
  toast("Recording 3 s...");
  let res = await fetch(API + q, { credentials: "same-origin" }).catch(() => null);
  if (res && res.status === 401 && (await login())) res = await fetch(API + q, { credentials: "same-origin" }).catch(() => null);
  if (!res || !res.ok) {
    const d = res ? await res.json().catch(() => ({})) : {};
    toast(d.error || "Recording failed");
    return;
  }
  const url = URL.createObjectURL(await res.blob());
  if ($("dbgPlayer").src) URL.revokeObjectURL($("dbgPlayer").src);
  $("dbgPlayer").src = url;
  $("dbgSave").href = url;
  $("dbgRecOut").hidden = false;
  loadDebug();  // the log has the mic levels
}

// ---- Firmware update (PIN): POST /firmware with the app image, then the board restarts ----------
let fwInfo = null;
async function loadFirmware() {
  const r = await tryApi("GET", "/firmware");
  if (!r) return;
  fwInfo = r.firmware;
  const app = (a) => a ? `${a.version} (${a.slot}, built ${a.built})` : "none";
  $("fwInfo").innerHTML = [["Running", app(fwInfo.running)], ["Other slot", app(fwInfo.other)],
    ["Largest image", `${Math.round(fwInfo.max_size / 1024)} KB`]]
    .map(([k, v]) => `<dt>${esc(k)}</dt><dd>${esc(v)}</dd>`).join("");
  $("fwBack").hidden = !fwInfo.can_go_back;
  if (fwInfo.other) $("fwBack").textContent = `Go back to ${fwInfo.other.version}`;
  if (!r.pin_set) $("fwMsg").textContent = "Set an admin PIN first (Security): updates need one.";
}

function postFirmware(file) {
  return new Promise((resolve) => {
    const x = new XMLHttpRequest();
    x.open("POST", API + "/firmware");
    x.setRequestHeader("Content-Type", "application/octet-stream");
    x.upload.onprogress = (e) => { if (e.lengthComputable) $("fwProgress").value = e.loaded / e.total; };
    x.onload = () => {
      let data;
      try { data = JSON.parse(x.responseText); } catch (e) { data = { ok: false, error: x.statusText }; }
      resolve({ status: x.status, data });
    };
    // The board drops the connection when it refuses an upload before reading it (no PIN, too big).
    x.onerror = () => resolve({ status: 0, data: { ok: false, error: "the board closed the connection: check the PIN and the file, then try again" } });
    x.send(file);
  });
}

/// After a restart: reload the page (the new firmware brings its own) once the board answers again.
function waitForRestart(what) {
  const msg = $("fwMsg");
  const start = Date.now();
  let wentDown = false;
  const poll = async () => {
    const s = Math.round((Date.now() - start) / 1000);
    msg.textContent = `${what} The board is restarting... ${s} s`;
    try {
      const opt = { cache: "no-store" };
      if (window.AbortSignal && AbortSignal.timeout) opt.signal = AbortSignal.timeout(2000);
      const res = await fetch(API + "/status", opt);
      if (res.ok && (wentDown || Date.now() - start > 8000)) return location.reload();
    } catch (e) {
      wentDown = true;
    }
    if (Date.now() - start > 120000) {
      msg.textContent = "The board did not come back within 2 minutes. Check the panel, or reconnect to its Wi-Fi.";
      return;
    }
    setTimeout(poll, 1000);
  };
  setTimeout(poll, 1500);
}

async function installFirmware() {
  const file = $("fwFile").files[0];
  if (!file) return;
  if (fwInfo && file.size > fwInfo.max_size) return toast("File too large for the app slot");
  if (!confirm(`Install ${file.name} (${Math.round(file.size / 1024)} KB)? The board restarts; a match in progress is lost.`)) return;
  // Log in first if the session ran out: a refused upload is cut off, not answered with 401.
  if (!(await tryApi("GET", "/firmware"))) return;
  const bar = $("fwProgress");
  $("fwInstall").disabled = true;
  bar.hidden = false;
  bar.value = 0;
  $("fwMsg").textContent = "Uploading...";
  let r = await postFirmware(file);
  if (r.status === 401 && (await login())) r = await postFirmware(file);
  bar.hidden = true;
  if (r.data.ok) return waitForRestart(`Installed ${r.data.version}.`);
  $("fwMsg").textContent = `Not installed: ${r.data.error || "failed"}`;
  $("fwInstall").disabled = false;
}

// ---- Wiring -------------------------------------------------------------------------------------
function wire() {
  document.querySelectorAll(".tabs button").forEach((b) => { b.onclick = () => showTab(b.dataset.tab); });
  $("boardView").open = localStorage.getItem("boardView") === "1";
  $("boardView").ontoggle = () => {
    localStorage.setItem("boardView", $("boardView").open ? "1" : "0");
    pollFrame();
  };
  document.addEventListener("visibilitychange", pollFrame);
  $("sec-debug").ontoggle = () => { if ($("sec-debug").open) loadDebug(); };
  // Only on the board (the simulator has no firmware to update: 404).
  fetch(API + "/firmware", { credentials: "same-origin" })
    .then((res) => { $("sec-firmware").hidden = res.status === 404; }).catch(() => {});
  $("sec-firmware").ontoggle = () => { if ($("sec-firmware").open) loadFirmware(); };
  $("fwFile").onchange = () => { $("fwInstall").disabled = !$("fwFile").files.length; $("fwMsg").textContent = ""; };
  $("fwInstall").onclick = installFirmware;
  $("fwBack").onclick = async () => {
    if (!fwInfo || !fwInfo.other || !confirm(`Go back to ${fwInfo.other.version}? The board restarts; a match in progress is lost.`)) return;
    if (await tryApi("POST", "/firmware/go-back", {})) waitForRestart(`Going back to ${fwInfo.other.version}.`);
  };
  $("dbgRefresh").onclick = loadDebug;
  $("dbgWhistle").onclick = () => tryApi("POST", "/debug/sound", { sound: "whistle" });
  $("dbgTone").onclick = () => tryApi("POST", "/debug/sound", { sound: "tone" });
  $("dbgRec").onclick = () => recordMic("");
  $("dbgRecEcho").onclick = () => recordMic("whistle");
  $("dbgCopy").onclick = async () => {
    try {
      await navigator.clipboard.writeText($("dbgLog").textContent);
      toast("Log copied");
    } catch (e) {
      toast("Copy failed: select the log text instead");
    }
  };
  $("dbgClearCrash").onclick = async () => {
    if (confirm("Delete the saved crash report?") && (await tryApi("DELETE", "/debug/crash"))) loadDebug();
  };
  document.querySelectorAll("[data-goto]").forEach((b) => { b.onclick = () => showTab(b.dataset.goto, b.dataset.section); });

  $("pointA").onclick = () => act("point", { team: "A", reason });
  $("pointB").onclick = () => act("point", { team: "B", reason });
  document.querySelectorAll("#reasons button").forEach((b) => {
    b.onclick = () => {
      reason = b.dataset.reason;
      document.querySelectorAll("#reasons button").forEach((x) => x.setAttribute("aria-checked", String(x === b)));
    };
  });
  $("undo").onclick = () => act("undo");
  $("tourForm").format.onchange = tourNameInputs;
  $("tourForm").onsubmit = async (e) => {
    e.preventDefault();
    const f = e.target;
    const body = {
      format: f.format.value, names: [...$("tourNames").querySelectorAll("input")].map((i) => i.value.trim()),
      win_points: Number(f.win_points.value), switch_at: Number(f.switch_at.value), rounds: Number(f.rounds.value),
    };
    if (await tryApi("POST", "/tournament", body)) loadTourney();
  };
  $("tourEnd").onclick = async () => {
    if (confirm("End the tournament? Standings stay over the games played.") && (await tryApi("DELETE", "/tournament")))
      loadTourney();
  };
  $("swap").onclick = () => act("swap");
  $("reset").onclick = () => { if (confirm("Reset the match to 0-0?")) act("reset"); };
  $("timerForm").onsubmit = (e) => {
    e.preventDefault();
    act("timer", { seconds: Number($("timerLen").value) });
  };
  $("timerStop").onclick = () => act("stop_timer");
  $("textForm").onsubmit = async (e) => {
    e.preventDefault();
    const text = $("boardText").value.trim();
    if (text && (await act("text", { text }))) $("boardText").value = "";
  };
  $("matchForm").onsubmit = async (e) => {
    e.preventDefault();
    const f = new FormData(e.target);
    const body = {
      team_a_name: f.get("team_a_name"), team_a_players: splitNames(f.get("team_a_players")),
      team_b_name: f.get("team_b_name"), team_b_players: splitNames(f.get("team_b_players")),
      win_points: +f.get("win_points"), best_of_sets: +f.get("best_of_sets"),
      point_cap: +f.get("point_cap"), deciding_set_point_cap: +f.get("deciding_set_point_cap"),
      first_server_team: f.get("first_server_team"), players_per_team: +f.get("players_per_team"),
      win_by_two: f.get("win_by_two") === "on", auto_swap_sides: f.get("auto_swap_sides") === "on",
    };
    // "" = auto (7 for sets to 21, 5 for sets to 15); 0 = never; N = every N points;
    // "atN" = once per set, when a team first reaches N.
    const sw = f.get("side_switch");
    if (sw.startsWith("at")) body.side_switch_at = +sw.slice(2);
    else if (sw !== "") body.side_switch_interval = +sw;
    if (await act("start", body)) {
      e.target.closest("details").open = false;
      toast("Match started");
    }
  };

  $("playerForm").onsubmit = async (e) => {
    e.preventDefault();
    const name = $("playerName").value.trim();
    if (name && (await tryApi("POST", "/players", { name }))) {
      $("playerName").value = "";
      loadPlayers();
    }
  };
  $("clearHistory").onclick = async () => {
    if (confirm("Delete all match history?") && (await tryApi("DELETE", "/history"))) loadHistory();
  };

  $("settingsForm").onsubmit = async (e) => {
    e.preventDefault();
    const f = e.target.elements;
    const body = {
      persona: f.persona.value, commentary: f.commentary.value, speech_rate: +f.speech_rate.value,
      volume: +f.volume.value, brightness_day: +f.brightness_day.value,
      brightness_sunset: +f.brightness_sunset.value, brightness_mode: f.brightness_mode.value,
    };
    if (f.digit_font.value) body.digit_font = f.digit_font.value;  // "" on a board without the setting
    if (f.digit_style.value) body.digit_style = f.digit_style.value;
    // Only what was changed here: the rest may have changed by voice meanwhile.
    for (const k of Object.keys(body)) if (String(body[k]) === String(savedSettings[k])) delete body[k];
    if (!Object.keys(body).length) return toast("Saved");
    const r = await tryApi("PUT", "/settings", body);
    if (r) { savedSettings = r.settings; toast("Saved"); }
  };
  $("llmForm").onsubmit = async (e) => {
    e.preventDefault();
    const f = e.target.elements;
    const body = { provider: f.provider.value, model: f.model.value };
    if (f.api_key.value) body.api_key = f.api_key.value;
    if (await tryApi("PUT", "/llm", body)) { toast("Saved"); loadLlm(); }
  };
  $("clearKey").onclick = async () => {
    if (confirm("Remove the API key?") && (await tryApi("PUT", "/llm", { api_key: "" }))) loadLlm();
  };
  $("wifiForm").onsubmit = async (e) => {
    e.preventDefault();
    const f = e.target.elements;
    const ok = await tryApi("POST", "/wifi/networks", { ssid: f.ssid.value, password: f.password.value, priority: +f.priority.value });
    if (ok) { e.target.reset(); toast("Network saved"); loadWifi(); }
  };
  $("scan").onclick = async () => {
    // The board scans in the background ("scanning": true): ask again until it is done.
    $("scan").disabled = true;
    let r = await tryApi("GET", "/wifi/scan");
    for (let i = 0; r && r.scanning && i < 8; i++) {
      await new Promise((ok) => setTimeout(ok, 1000));
      r = await tryApi("GET", "/wifi/scan");
    }
    $("scan").disabled = false;
    if (!r) return;
    $("wifiScan").innerHTML = r.networks.map((n) => `<option value="${esc(n.ssid)}">${n.rssi} dBm${n.secure ? "" : " · open"}</option>`).join("");
    // Also as buttons: phone browsers hardly show a datalist.
    $("scanList").innerHTML = r.networks.map((n, i) => `<button type="button" data-i="${i}">${esc(n.ssid)} <small>${n.rssi} dBm${n.secure ? "" : " · open"}</small></button>`).join("");
    $("scanList").querySelectorAll("button").forEach((b) => {
      b.onclick = () => {
        const f = $("scan").form;
        f.ssid.value = r.networks[+b.dataset.i].ssid;
        f.password.focus();
      };
    });
    toast(`${r.networks.length} networks found`);
  };
  $("watchForm").onsubmit = async (e) => {
    e.preventDefault();
    const f = e.target.elements;
    const r = await tryApi("PUT", "/watch", { token: f.token.value });
    if (!r) return;
    f.token.value = "";
    f.token.placeholder = r.token_set ? "•••••••• (set — type to replace)" : "not set";
    toast(r.token_set ? "Token saved" : "Token removed");
  };
  $("pinForm").onsubmit = async (e) => {
    e.preventDefault();
    const f = e.target.elements;
    const body = { pin: f.pin.value };
    if (!$("curPinRow").hidden) body.current_pin = f.current_pin.value;
    if (await tryApi("PUT", "/auth/pin", body)) {
      e.target.reset();
      toast("PIN saved");
      checkPin();
      loadSettings();
    }
  };
  $("logout").onclick = async () => { if (await tryApi("POST", "/auth/logout", {})) toast("Logged out"); };
}

async function checkPin() {
  const a = await tryApi("GET", "/auth");
  if (a) $("pinNotice").hidden = a.pin_set;
}

wire();
connect();
pollFrame();
loadClimate();
setInterval(loadClimate, 30000);
checkPin();
// Deep links: /admin/#settings, #players, #tourney, #history.
const start = location.hash.slice(1);
if ($("tab-" + start)) showTab(start);
