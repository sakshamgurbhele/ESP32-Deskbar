/* Deskbar simulator: draws the 172x640 bar from /api/state.
   The real bar runs the same screens in firmware; this page is for building
   them, and doubles as a live display on the iPad (?kiosk=1). */
(function () {
  "use strict";

  const $ = (id) => document.getElementById(id);
  const esc = (s) => String(s ?? "").replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));

  // ---- token + kiosk --------------------------------------------------------
  // The token lives in localStorage so a home-screen launch (which starts a
  // fresh session) still has it. It's the LAN token for this Mac only.
  const params = new URLSearchParams(location.search);
  if (params.get("token")) {
    localStorage.setItem("deskbar-token", params.get("token"));
    params.delete("token");
    history.replaceState(null, "", location.pathname + (params.toString() ? "?" + params : ""));
  }
  const token = localStorage.getItem("deskbar-token") || "";
  const standalone = window.matchMedia("(display-mode: fullscreen), (display-mode: standalone)").matches || navigator.standalone === true;
  let kiosk = params.get("kiosk") === "1" || standalone;

  const headers = (extra) => Object.assign(token ? { "X-Deskbar-Token": token } : {}, extra || {});

  async function api(path, body) {
    const res = await fetch(path, body === undefined ? { headers: headers() } : {
      method: "POST", headers: headers({ "Content-Type": "application/json" }), body: JSON.stringify(body),
    });
    const data = await res.json().catch(() => ({}));
    if (!res.ok) throw new Error(data.error || res.statusText);
    return data;
  }

  // ---- layout ---------------------------------------------------------------
  // On its side (like the bar lying on its long edge): 640 x 172.
  let land = new URLSearchParams(location.search).get("land") === "1";
  try { if (!location.search.includes("land=")) land = localStorage.getItem("deskbar-land") === "1"; } catch (e) {}

  function fit() {
    document.body.classList.toggle("kiosk", kiosk);
    const box = $("case");
    const w = land ? 640 : 172, h = land ? 172 : 640;
    let scale;
    if (kiosk) {
      scale = Math.min(innerHeight / h, innerWidth / w);
    } else {
      scale = Math.min((innerHeight - 60) / (h + 36), (innerWidth - 24) / (w + 20), 2.2);
    }
    box.style.transform = `scale(${Math.max(0.4, scale)})`;
  }
  addEventListener("resize", fit);

  // Same layout as the firmware on its side: each screen's pieces go into
  // side-by-side columns. One character per piece, in page order: its column,
  // or "-" to hide it; the last character repeats.
  const LAND = { home: "00111233", muse: "0111", claude: "10111", football: "1012", music: "101111222",
                 pet: "10112", focus: "1011111", planes: "-012", calendar: "101" };
  function setLand(on) {
    land = on;
    document.body.classList.toggle("land", on);
    document.querySelectorAll(".screen").forEach((scr) => {
      if (!scr._kids) scr._kids = [...scr.children];
      scr._kids.forEach((k) => { k.classList.remove("land-hide"); scr.appendChild(k); });
      scr.querySelectorAll(":scope > .col").forEach((c) => c.remove());
      const spec = LAND[scr.dataset.screen];
      if (!on || !spec) return;
      const n = Math.max(...[...spec].filter((c) => c !== "-").map(Number)) + 1;
      const cols = Array.from({ length: n }, () => {
        const c = document.createElement("div");
        c.className = "col";
        scr.appendChild(c);
        return c;
      });
      scr._kids.forEach((k, i) => {
        const ch = spec[Math.min(i, spec.length - 1)];
        if (ch === "-") k.classList.add("land-hide");
        else cols[Math.min(+ch, n - 1)].appendChild(k);
      });
    });
    try { localStorage.setItem("deskbar-land", on ? "1" : ""); } catch (e) {}
    fit();
  }
  $("land-link").addEventListener("click", (e) => { e.preventDefault(); setLand(!land); });
  setLand(land);

  // Keep the iPad's screen on while it's acting as a bar.
  let wakeLock = null;
  async function keepAwake() {
    if (!kiosk || !("wakeLock" in navigator) || document.visibilityState !== "visible") return;
    try { wakeLock = await navigator.wakeLock.request("screen"); } catch (e) { wakeLock = null; }
  }
  document.addEventListener("visibilitychange", keepAwake);
  $("kiosk-link").addEventListener("click", (e) => { e.preventDefault(); kiosk = true; fit(); keepAwake(); });
  fit();
  keepAwake();

  // ---- screens + navigation ---------------------------------------------------
  const allScreens = [...document.querySelectorAll(".screen")].map((el) => el.dataset.screen);
  let order = allScreens.slice();
  let current = 0;

  function buildDots() {
    const nav = $("dots");
    nav.innerHTML = "";
    order.forEach((name, i) => {
      const d = document.createElement("i");
      d.title = name;
      d.addEventListener("click", () => go(i));
      nav.appendChild(d);
    });
  }

  function go(i) {
    current = (i + order.length) % order.length;
    const name = order[current];
    document.querySelectorAll(".screen").forEach((el) => {
      const idx = order.indexOf(el.dataset.screen);
      el.classList.toggle("active", idx === current);
      el.classList.toggle("left", idx !== -1 && idx < current);
      el.hidden = idx === -1;
    });
    [...$("dots").children].forEach((d, k) => d.classList.toggle("on", k === current));
    history.replaceState(null, "", location.pathname + location.search + "#" + name);
  }
  const goName = (name) => { const i = order.indexOf(name); if (i >= 0) go(i); };

  function setOrder(list) {
    const valid = (list || []).filter((n) => allScreens.includes(n));
    if (!valid.length || valid.join() === order.join()) return;
    const name = order[current];
    order = valid;
    buildDots();
    go(Math.max(0, order.indexOf(name)));
  }

  buildDots();
  go(Math.max(0, order.indexOf(location.hash.slice(1))));

  addEventListener("keydown", (e) => {
    if (e.key === "ArrowRight" || e.key === "ArrowDown") go(current + 1);
    if (e.key === "ArrowLeft" || e.key === "ArrowUp") go(current - 1);
    if (e.key === "k") { kiosk = !kiosk; fit(); }
    if (e.key === "f") flip();
    if (e.key === "r") setLand(!land);
  });
  // Stand-in for the bar's motion sensor: the firmware sends the same two
  // actions when the bar is laid face down and picked up.
  let faceDown = false;
  async function flip() {
    faceDown = !faceDown;
    try { S.timer = await api("/api/timer", { action: faceDown ? "face_down" : "face_up" }); render(); } catch (err) { faceDown = !faceDown; }
  }
  $("flip-link").addEventListener("click", (e) => { e.preventDefault(); flip(); });
  let wheelAt = 0;
  $("bar").addEventListener("wheel", (e) => {
    e.preventDefault();
    const now = Date.now();
    if (now - wheelAt < 450 || Math.abs(e.deltaX) + Math.abs(e.deltaY) < 12) return;
    wheelAt = now;
    go(current + ((e.deltaY || e.deltaX) > 0 ? 1 : -1));
  }, { passive: false });
  let downX = null, downY = null;
  $("bar").addEventListener("pointerdown", (e) => { downX = e.clientX; downY = e.clientY; });
  $("bar").addEventListener("pointerup", (e) => {
    if (downX === null) return;
    const dx = e.clientX - downX, dy = e.clientY - downY;
    downX = null;
    if (Math.abs(dx) > 40 && Math.abs(dx) > Math.abs(dy)) go(current + (dx < 0 ? 1 : -1));
  });

  // ---- time helpers -------------------------------------------------------------
  let S = null;            // last state from the server
  let offset = 0;          // server epoch - local epoch, seconds
  let tz = "Europe/Dublin";
  const nowEpoch = () => Date.now() / 1000 + offset;
  const fmt = (opts) => new Intl.DateTimeFormat("en-IE", Object.assign({ timeZone: tz }, opts));
  const hm = (iso) => iso ? fmt({ hour: "2-digit", minute: "2-digit", hour12: false }).format(new Date(iso)) : "";
  const dayName = (iso) => fmt({ weekday: "short", day: "numeric", month: "short" }).format(new Date(iso));
  const sameDay = (a, b) => fmt({ year: "numeric", month: "2-digit", day: "2-digit" }).format(a) === fmt({ year: "numeric", month: "2-digit", day: "2-digit" }).format(b);
  const mmss = (s) => { s = Math.max(0, Math.round(s)); return `${String(Math.floor(s / 60)).padStart(2, "0")}:${String(s % 60).padStart(2, "0")}`; };
  function until(iso) {
    const s = (new Date(iso).getTime() / 1000) - nowEpoch();
    if (s <= 0) return "now";
    const m = Math.round(s / 60);
    if (m < 60) return `in ${m} min`;
    const h = Math.floor(m / 60);
    if (h < 24) return `in ${h} h ${m % 60} min`;
    return `in ${Math.round(h / 24)} days`;
  }

  // ---- polling --------------------------------------------------------------------
  let lastAlert = 0;
  let netOk = false;
  async function poll() {
    try {
      const st = await api(`/api/state?since=${lastAlert}`);
      offset = st.epoch - Date.now() / 1000;
      tz = st.config.timezone || tz;
      S = st;
      netOk = true;
      setOrder(st.config.screens);
      for (const a of st.alerts) { if (a.id > lastAlert) { lastAlert = a.id; showAlert(a); } }
      render();
    } catch (e) {
      netOk = false;
      $("strip-net").className = "dot bad";
      $("strip-net").title = "Server: " + e.message;
    }
  }
  setInterval(poll, 2000);
  poll();

  // ---- alerts -----------------------------------------------------------------------
  let alertTimer = null;
  function showAlert(a) {
    if (nowEpoch() - a.at > a.ttl) return;
    const box = $("alert");
    box.className = a.kind;
    $("alert-title").textContent = a.title;
    $("alert-body").textContent = a.body || "";
    box.hidden = false;
    if (a.screen) goName(a.screen);
    clearTimeout(alertTimer);
    alertTimer = setTimeout(() => { box.hidden = true; }, Math.min(a.ttl, 30) * 1000);
  }
  $("alert").addEventListener("click", () => {
    if ($("alert").className === "pair") { location.href = "settings.html"; return; }  // the Allow button is there
    $("alert").hidden = true;
  });

  // ---- rendering ---------------------------------------------------------------------
  const data = (name) => (S && S[name] && S[name].data) || null;
  const CLAUDE_LABEL = { idle: "Idle", working: "Working", needs_you: "Needs you", done: "Done" };

  function render() {
    if (!S) return;
    $("strip-net").className = "dot ok";
    $("strip-net").title = "Server connected";
    $("strip-claude").className = "dot " + S.claude.state;
    renderHome(); renderClaude(); renderFootball(); renderMusic(); renderPetText(); renderFocus(); renderPlanes(); renderCalendar();
    faceDown = !!S.timer.face_down;
    $("facedown").hidden = !faceDown;
    $("facedown-sub").textContent = S.timer.phase === "work" && S.timer.running ? "Focusing" : "Screen off";
  }

  function renderClock() {
    const d = new Date(nowEpoch() * 1000);
    const parts = fmt({ hour: "2-digit", minute: "2-digit", hour12: false }).formatToParts(d);
    const h = parts.find((p) => p.type === "hour").value, m = parts.find((p) => p.type === "minute").value;
    $("clock-h").textContent = h; $("clock-m").textContent = m;
    $("strip-time").textContent = `${h}:${m}`;
    $("date").textContent = fmt({ weekday: "long", day: "numeric", month: "long" }).format(d);
  }

  const WX_WORD = { clear: "Clear", partly: "Partly", cloud: "Cloudy", fog: "Fog", drizzle: "Drizzle",
                   rain: "Rain", showers: "Showers", snow: "Snow", storm: "Storm" };
  function renderHome() {
    const wx = data("weather");
    if (wx) {
      Sprites.drawWeather($("wx-icon").getContext("2d"), wx.icon, wx.is_day);
      $("wx-temp").textContent = `${wx.temp}°`;
      $("wx-label").textContent = wx.label;
      const rain = wx.rain_next_3h != null ? ` · rain ${wx.rain_next_3h}%` : "";
      $("wx-extra").textContent = `H ${wx.high}°  L ${wx.low}°${rain}`;
      // the next three days; a likely shower beats the word, as on the bar
      const days = (wx.days || []).slice(0, 3);
      const deg = (v) => (v == null ? "–" : `${v}°`);
      $("wx-days").innerHTML = days.map((d, i) => {
        const wet = d.rain_pct != null && d.rain_pct >= 40;
        return `<div><span class="muted">${esc(d.day)}</span><canvas width="44" height="44" data-i="${i}"></canvas>` +
          `<b>${deg(d.high)}/${deg(d.low)}</b><span class="${wet ? "rain" : "muted"}">${wet ? `${d.rain_pct}% rain` : esc(WX_WORD[d.icon] || "")}</span></div>`;
      }).join("");
      $("wx-days").querySelectorAll("canvas").forEach((c) => Sprites.drawWeather(c.getContext("2d"), days[+c.dataset.i].icon, true));
    } else {
      $("wx-label").textContent = S.weather.error ? "Weather unavailable" : "";
    }
    const cal = data("calendar");
    const next = cal && (cal.events || []).find((e) => !e.all_day);
    const hol = cal && (cal.holidays || []).find((h) => daysUntil(h.date) <= 2);
    if (next) {
      $("home-next").innerHTML = `<div class="k">${next.now ? "Now" : esc(until(next.start))}</div><div>${esc(next.title)}</div>`;
    } else if (hol) {
      const n = daysUntil(hol.date);
      $("home-next").innerHTML = `<div class="k">${n === 0 ? "Today" : n === 1 ? "Tomorrow" : dateLabel(hol.date)}</div><div>${esc(hol.title)}</div>`;
    } else {
      $("home-next").innerHTML = "";
    }
    const m = S.music || {};
    const what = m.source && (m.title || m.app);
    const where = m.source === "spotify" ? "Spotify" : (m.where || "speaker");
    $("home-music").innerHTML = what
      ? `<div class="k">${m.state === "PLAYING" ? "Playing" : "Paused"} on ${esc(where)}</div><div class="clamp">${esc(what)}${m.artist ? " · " + esc(m.artist) : ""}</div>`
      : "";
    const c = S.claude;
    $("home-claude").innerHTML = `<i class="dot ${c.state}"></i><span>Claude: ${CLAUDE_LABEL[c.state]}${c.project ? " · " + esc(c.project) : ""}</span>`;
  }

  function renderClaude() {
    const c = S.claude;
    $("claude-orb").className = "orb " + c.state;
    $("claude-state").textContent = CLAUDE_LABEL[c.state];
    let detail = "";
    if (c.state === "needs_you") detail = c.message || "Waiting for you";
    else if (c.state === "working") detail = [c.project, c.tool].filter(Boolean).join(" · ") || "Thinking";
    else if (c.state === "done") detail = (c.project ? c.project + " · " : "") + "finished";
    else detail = c.sessions ? "Waiting for your next prompt" : "No Claude Code session yet";
    if (c.since && c.state !== "idle") detail += ` · ${Math.max(0, Math.round((nowEpoch() - c.since) / 60))} min`;
    $("claude-detail").textContent = detail;
    $("claude-sessions").textContent = c.sessions;
    $("claude-done").textContent = c.finished_today;
  }

  function teamRow(t) {
    if (!t) return "";
    const logo = t.logo ? `<img src="${esc(t.logo)}" alt="">` : "";
    return `<div class="team">${logo}<span>${esc(t.name)}</span><span class="score">${t.score ?? ""}</span></div>`;
  }
  function matchLine(m) {
    const h = m.home || {}, a = m.away || {};
    if (m.state === "pre") return `<b>${hm(m.start)}</b> ${esc(h.abbr)} v ${esc(a.abbr)}`;
    const tag = m.state === "in" ? ` <span style="color:var(--red)">${esc(m.clock || m.detail)}</span>` : ` <span class="muted">${esc(m.detail)}</span>`;
    return `<b>${esc(h.abbr)} ${h.score ?? ""}-${a.score ?? ""} ${esc(a.abbr)}</b>${tag}`;
  }

  function renderFootball() {
    const fb = data("football");
    const main = $("fb-main"), list = $("fb-list");
    if (!fb) { main.innerHTML = `<div class="card muted">${esc(S.football.error || "Loading scores…")}</div>`; return; }
    const m = fb.match;
    if (m) {
      $("fb-league").textContent = m.league_name || "Football";
      const live = m.state === "in";
      const status = m.state === "pre" ? `Kick-off ${hm(m.start)} · ${until(m.start)}` : (live ? (m.clock || m.detail) : m.detail);
      const scorers = (m.goals || []).map((g) => `${esc(g.player || "Goal")} ${esc(g.minute || "")}${g.penalty ? " (pen)" : ""}${g.own_goal ? " (og)" : ""}`).join("<br>");
      main.innerHTML = `<div class="match"><div class="teams">${teamRow(m.home)}${teamRow(m.away)}</div>
        <div class="status ${live ? "live" : ""}">${live ? "● " : ""}${esc(status)}</div>
        ${scorers ? `<div class="scorers">${scorers}</div>` : ""}</div>`;
    } else if (fb.next) {
      const n = fb.next;
      $("fb-league").textContent = n.league_name || "Next match";
      main.innerHTML = `<div class="match"><div class="muted small">Next match</div><div class="teams" style="margin-top:6px">${teamRow({ ...n.home, score: "" })}${teamRow({ ...n.away, score: "" })}</div>
        <div class="status">${esc(dayName(n.start))} · ${hm(n.start)}</div><div class="countdown">${esc(until(n.start))}</div></div>`;
    } else if (fb.note) {
      $("fb-league").textContent = fb.team.name || "Football";
      main.innerHTML = `<div class="card muted small">${esc(fb.note)}</div>`;
    } else if (!fb.team.id) {
      $("fb-league").textContent = "Football";
      main.innerHTML = `<div class="card muted small">Pick your team in <a href="settings.html#sec-football">Settings</a> and it'll follow them here.</div>`;
    } else {
      main.innerHTML = "";
    }
    const items = [];
    if (fb.last && (!m || m.id !== fb.last.id)) items.push(`<div class="item"><span class="muted">Last:</span> ${matchLine(fb.last)}</div>`);
    const rows = (fb.today && fb.today.length) ? fb.today : (fb.upcoming || []);
    const leagues = [...new Set(rows.slice(0, 6).map((r) => r.league_name).filter(Boolean))];
    const mainLeague = (m || fb.next || {}).league_name;
    const isToday = fb.today && fb.today.length;
    const heading = leagues.length === 1 && leagues[0] !== mainLeague
      ? (isToday ? "Today: " : "") + leagues[0] : (isToday ? "Also today" : "Coming up");
    if (rows.length) items.push(`<div class="label" style="margin-top:4px">${esc(heading)}</div>`);
    for (const r of rows.slice(0, land ? 4 : 6)) {
      const when = (!fb.today || !fb.today.length) && r.state === "pre" ? `<span class="muted">${esc(dayName(r.start))}</span><br>` : "";
      items.push(`<div class="item">${when}${matchLine(r)}</div>`);
    }
    if (!items.length && !m && !fb.next) items.push(`<div class="item muted">No matches today</div>`);
    const t = fb.table, table = [];
    if (t && t.rows && t.rows.length) {
      table.push(`<div class="label" style="margin-top:6px">${esc(t.league || "Table")}</div>`);
      table.push(`<table class="table"><tr class="muted"><td>#</td><td></td><td>P</td><td>Pts</td></tr>${t.rows.map((r) =>
        `<tr class="${r.mine ? "mine" : ""}"><td>${esc(r.rank)}</td><td>${esc(r.abbr)}</td><td class="muted">${esc(r.played ?? "")}</td><td>${esc(r.points ?? "")}</td></tr>`).join("")}</table>`);
    }
    list.innerHTML = items.join("");
    $("fb-table").innerHTML = table.join("");
  }

  // music
  let spAt = 0, spPos = null;
  function renderMusic() {
    const m = S.music || {};
    const sp = data("speaker");
    $("mu-speaker").textContent = m.where || (sp && sp.name) || "Music";
    if (!m.source) {
      const err = S.speaker.error;
      $("mu-title").textContent = err ? "Speaker not answering" : "Looking for your Google Home…";
      $("mu-artist").textContent = err || "Or open Spotify on the Mac";
      $("mu-art").hidden = true; $("mu-art-empty").hidden = false;
      spPos = null;
      return;
    }
    const playing = m.state === "PLAYING" || m.state === "BUFFERING";
    $("mu-title").textContent = m.is_ad ? "Advert" : (m.title || m.app || "Nothing playing");
    const bt = m.source === "speaker" && !m.title && /bluetooth/i.test(m.app || "") ? "From a phone over Bluetooth" : null;
    $("mu-artist").textContent = bt || [m.artist, m.source === "speaker" && m.app && m.title ? m.app : null].filter(Boolean).join(" · ");
    if (m.image) {
      if ($("mu-art").getAttribute("src") !== m.image) $("mu-art").src = m.image;
      $("mu-art").hidden = false; $("mu-art-empty").hidden = true;
    } else { $("mu-art").hidden = true; $("mu-art-empty").hidden = false; }
    $("mu-toggle").textContent = playing ? "⏸" : "▶";
    $("mu-vol").style.width = `${Math.round((m.muted ? 0 : (m.volume || 0)) * 100)}%`;
    spAt = Date.now(); spPos = m.position;
  }
  function tickProgress() {
    const m = S && S.music;
    if (!m || !m.duration || spPos == null) { $("mu-progress").style.width = "0"; return; }
    const pos = spPos + (m.state === "PLAYING" ? (Date.now() - spAt) / 1000 : 0);
    $("mu-progress").style.width = `${Math.min(100, (pos / m.duration) * 100)}%`;
  }
  document.querySelectorAll("[data-sp]").forEach((b) => b.addEventListener("click", async (e) => {
    e.stopPropagation();
    try { await api("/api/music", { action: b.dataset.sp }); poll(); }
    catch (err) { showAlert({ kind: "error", title: "Music", body: err.message, at: nowEpoch(), ttl: 5 }); }
  }));

  // visualizer: real mic if allowed, otherwise a gentle fake when music plays
  let analyser = null, freq = null;
  $("viz-mic").addEventListener("click", async () => {
    try {
      const stream = await navigator.mediaDevices.getUserMedia({ audio: true });
      const ac = new (window.AudioContext || window.webkitAudioContext)();
      analyser = ac.createAnalyser(); analyser.fftSize = 128; analyser.smoothingTimeConstant = 0.75;
      ac.createMediaStreamSource(stream).connect(analyser);
      freq = new Uint8Array(analyser.frequencyBinCount);
      $("viz-mic").textContent = "Listening to the room";
    } catch (e) { $("viz-mic").textContent = "Mic not available"; }
  });
  const vizBars = new Array(16).fill(0);
  function drawViz(t) {
    const cv = $("viz"), ctx = cv.getContext("2d");
    const W = cv.width, H = cv.height;
    ctx.clearRect(0, 0, W, H);
    const playing = !!(S && S.music && S.music.state === "PLAYING");
    if (analyser) analyser.getByteFrequencyData(freq);
    const n = vizBars.length, gap = 3, bw = (W - gap * (n - 1)) / n;
    for (let i = 0; i < n; i++) {
      let target;
      if (analyser) {
        const lo = Math.floor(Math.pow(i / n, 1.6) * freq.length), hi = Math.max(lo + 1, Math.floor(Math.pow((i + 1) / n, 1.6) * freq.length));
        let sum = 0; for (let k = lo; k < hi; k++) sum += freq[k];
        target = sum / (hi - lo) / 255;
      } else if (playing) {
        target = 0.25 + 0.35 * Math.abs(Math.sin(t / 380 + i * 0.7)) * Math.abs(Math.sin(t / 910 + i * 1.9)) + 0.25 * Math.abs(Math.sin(t / 157 + i * 2.3)) * (i < 5 ? 1 : 0.6);
      } else target = 0.03;
      vizBars[i] += (target - vizBars[i]) * 0.25;
      const h = Math.max(2, vizBars[i] * H);
      const hue = 25 + i * 14;
      ctx.fillStyle = `hsl(${hue} 85% 60%)`;
      ctx.fillRect(i * (bw + gap), H - h, bw, h);
    }
  }

  // pet
  function renderPetText() {
    const p = S.pet;
    $("pet-name").textContent = `${p.name} · ${p.kind}`;
    const words = { happy: "Happy", ok: "Content", sad: "Lonely", hungry: "Hungry", tired: "Sleepy", sleep: "Asleep",
      love: "Loves you", eat: "Munching", play: "Playing!", celebrate: "Celebrating!", proud: "Proud of you", full: "Too full", yawn: "Yawn…" };
    $("pet-mood").textContent = words[p.mood] || p.mood;
    const bar = (id, v) => { const el = $(id); el.style.width = v + "%"; el.style.background = v < 25 ? "var(--red)" : v < 50 ? "var(--amber)" : "var(--green)"; };
    bar("pet-food", p.fullness); bar("pet-joy", p.happiness); bar("pet-energy", p.energy);
  }
  async function petAction(action) {
    try { S.pet = await api("/api/pet", { action }); renderPetText(); } catch (e) { /* ignore */ }
  }
  document.querySelectorAll("[data-pet]").forEach((b) => b.addEventListener("click", (e) => { e.stopPropagation(); petAction(b.dataset.pet); }));
  $("pet-canvas").addEventListener("click", () => petAction("pet"));

  // focus
  const C = 2 * Math.PI * 70;
  $("fo-arc").style.strokeDasharray = `${C}`;
  function focusLeft(t) {
    if (t.running && t.ends_at) return Math.max(0, t.ends_at - nowEpoch());
    return t.left_s;
  }
  function renderFocus() {
    const t = S.timer;
    $("fo-phase").textContent = t.phase === "break" ? "Break" : t.phase === "work" ? "Focus" : "Focus timer";
    $("fo-main").textContent = t.phase === "idle" ? `Start ${Math.round(t.length_s / 60)} min` : t.paused ? "Resume" : "Pause";
    $("fo-flip").hidden = !(t.flip && t.phase === "idle");
    $("fo-arc").classList.toggle("break", t.phase === "break");
    $("fo-today").textContent = t.done_today ? `${t.done_today} session${t.done_today > 1 ? "s" : ""} · ${t.minutes_today} min today` : "No sessions yet today";
    $("fo-dots").textContent = "●".repeat(Math.min(t.done_today, 8));
    tickFocus();
  }
  function tickFocus() {
    if (!S) return;
    const t = S.timer;
    const left = focusLeft(t);
    $("fo-time").textContent = mmss(left);
    const frac = t.phase === "idle" ? 1 : left / Math.max(1, t.length_s);
    $("fo-arc").style.strokeDashoffset = `${C * (1 - frac)}`;
  }
  document.querySelectorAll("[data-timer]").forEach((b) => b.addEventListener("click", async (e) => {
    e.stopPropagation();
    try { S.timer = await api("/api/timer", { action: b.dataset.timer }); renderFocus(); } catch (err) { /* ignore */ }
  }));

  // planes
  function renderPlanes() {
    const pl = data("planes");
    if (!pl) { $("pl-main").innerHTML = `<div class="card muted">${esc(S.planes.error || "Scanning the sky…")}</div>`; return; }
    const p = pl.nearest;
    if (!p) {
      $("pl-main").innerHTML = `<div class="plane"><div class="muted">Quiet skies</div><div class="small muted">Nothing within ${pl.radius_nm} nm right now</div></div>`;
    } else {
      const r = p.route;
      const name = (r && r.flight) || p.callsign || p.reg || p.hex;
      const airline = (r && r.airline) || p.airline || p.type_name || "";
      const route = r && r.guess === "leaving" && r.from ? `<div class="route">${esc(r.from)} →</div><div class="cities">Leaving ${esc(r.from_city || r.from)}</div>`
        : r && r.guess === "landing" && r.to ? `<div class="route">→ ${esc(r.to)}</div><div class="cities">Landing at ${esc(r.to_city || r.to)}</div>`
        : r && r.from && r.to ? `<div class="route">${esc(r.from)} → ${esc(r.to)}</div><div class="cities">${esc(r.from_city)} to ${esc(r.to_city)}</div>` : "";
      const climb = p.climb_fpm > 300 ? "ft climbing" : p.climb_fpm < -300 ? "ft descending" : "ft";
      $("pl-main").innerHTML = `<div class="plane">
        <div class="arrow" style="transform: rotate(${p.bearing}deg)">↑</div>
        <div class="call">${esc(name)}</div><div class="small muted">${esc(airline)}</div>${route}
        <div class="facts">
          <div><b>${p.alt_ft != null ? p.alt_ft.toLocaleString() : "?"}</b>${climb}</div>
          <div><b>${p.speed_kt ?? "?"}</b>kt</div>
          <div><b>${p.dist_nm}</b>nm ${esc(p.from_dir || "")}</div>
          <div><b>${esc(p.type || "?")}</b>${esc(p.type_name && p.type_name !== p.type ? p.type_name : "")}</div>
        </div></div>`;
    }
    $("pl-list").innerHTML = (pl.list || []).slice(1, 5).map((q) => {
      const n = (q.route && q.route.flight) || q.callsign || q.reg || q.hex;
      const where = q.route && q.route.to ? ` → ${esc(q.route.to)}` : q.route && q.route.from ? ` ${esc(q.route.from)} →` : "";
      return `<div class="item"><b>${esc(n)}</b>${where} <span class="muted">· ${esc(q.type || "")} · ${q.alt_ft != null ? q.alt_ft.toLocaleString() + " ft" : ""} · ${q.dist_nm} nm</span></div>`;
    }).join("");
    const credit = pl.source && /^https:\/\//.test(pl.source_url || "")
      ? `<br>Flight data from <a href="${esc(pl.source_url)}" target="_blank" rel="noopener">${esc(pl.source)}</a>` : "";
    $("pl-count").innerHTML = `${esc(pl.count)} in the air · ${esc(pl.on_ground)} on the ground nearby${credit}`;
  }

  // calendar
  // "2026-12-26" -> "Sat 26 Dec", read as a plain calendar date (no time zone shift)
  function dateLabel(ymd) {
    const [y, m, d] = ymd.split("-").map(Number);
    return new Intl.DateTimeFormat("en-IE", { weekday: "short", day: "numeric", month: "short", timeZone: "UTC" })
      .format(new Date(Date.UTC(y, m - 1, d)));
  }
  function todayYmd() {
    return fmt({ year: "numeric", month: "2-digit", day: "2-digit" }).formatToParts(new Date(nowEpoch() * 1000))
      .reduce((o, p) => (o[p.type] = p.value, o), {});
  }
  function daysUntil(ymd) {
    const t = todayYmd();
    const a = Date.UTC(+t.year, +t.month - 1, +t.day);
    const [y, m, d] = ymd.split("-").map(Number);
    return Math.round((Date.UTC(y, m - 1, d) - a) / 86400000);
  }
  function holidayItems(cal) {
    return (cal && cal.holidays || []).map((h) => {
      const n = daysUntil(h.date);
      const when = n === 0 ? "Today" : n === 1 ? "Tomorrow" : dateLabel(h.date);
      return `<div class="item"><b>${esc(when)}</b> ${esc(h.title)}</div>`;
    }).join("");
  }

  function renderCalendar() {
    const cal = data("calendar");
    $("ca-day").textContent = fmt({ weekday: "long", day: "numeric", month: "short" }).format(new Date(nowEpoch() * 1000));
    if (!cal || !cal.configured) {
      $("ca-main").innerHTML = `<div class="card small">Connect your Google Calendar in <a href="settings.html#sec-calendar">Settings</a>.</div>`;
      const hol = holidayItems(cal);
      $("ca-list").innerHTML = hol ? `<div class="label" style="margin-top:4px">Holidays</div>${hol}` : "";
      return;
    }
    const evs = cal.events || [];
    const timed = evs.filter((e) => !e.all_day);
    const head = timed.find((e) => e.now) || timed[0];
    if (head) {
      const when = head.now ? `Now · until ${hm(head.end)}` : `${sameDay(new Date(head.start), new Date(nowEpoch() * 1000)) ? "" : dayName(head.start) + " · "}${hm(head.start)}–${hm(head.end)}`;
      $("ca-main").innerHTML = `<div class="event-now"><div class="when">${esc(when)}</div><div class="what">${esc(head.title)}</div>
        ${head.location ? `<div class="where">${esc(head.location)}</div>` : ""}
        ${head.now ? "" : `<div class="countdown">${esc(until(head.start))}</div>`}</div>`;
    } else {
      $("ca-main").innerHTML = `<div class="card muted">Nothing else today</div>`;
    }
    const today = new Date(nowEpoch() * 1000);
    const rows = evs.filter((e) => e !== head).slice(0, 6).map((e) => {
      const d = new Date(e.start);
      const when = e.all_day ? (daysUntil(e.date) === 0 ? "All day" : dateLabel(e.date))
        : (sameDay(d, today) ? hm(e.start) : `${fmt({ weekday: "short" }).format(d)} ${hm(e.start)}`);
      return `<div class="item"><b>${esc(when)}</b> ${esc(e.title)}</div>`;
    }).join("");
    const hol = holidayItems(cal);
    $("ca-list").innerHTML = rows + (hol ? `<div class="label" style="margin-top:4px">Holidays</div>${hol}` : "");
  }

  // ---- animation loop ----------------------------------------------------------------
  let lastSec = -1;
  function frame(t) {
    const sec = Math.floor(Date.now() / 1000);
    if (sec !== lastSec) {
      lastSec = sec;
      renderClock();
      tickFocus();
      tickProgress();
      if (S && sec % 15 === 0) { renderHome(); renderClaude(); renderCalendar(); }
    }
    const name = order[current];
    if (name === "pet" && S) Sprites.drawPet($("pet-canvas").getContext("2d"), S.pet.kind, S.pet.mood, t);
    if (name === "muse") Sprites.drawMuse($("muse-canvas").getContext("2d"), t, Math.floor(t / 4000) % 2 === 0);
    if (name === "music") drawViz(t);
    requestAnimationFrame(frame);
  }
  requestAnimationFrame(frame);
})();
