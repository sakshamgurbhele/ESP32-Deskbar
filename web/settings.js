/* Deskbar settings page. Every change is saved straight away and the bar picks
   it up on its next poll; nothing here needs a restart. */
(() => {
  "use strict";
  const $ = (id) => document.getElementById(id);
  const esc = (s) => String(s ?? "").replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));

  const params = new URLSearchParams(location.search);
  if (params.get("token")) {
    localStorage.setItem("deskbar-token", params.get("token"));
    history.replaceState(null, "", location.pathname);
  }
  const token = localStorage.getItem("deskbar-token") || "";
  const headers = (h = {}) => (token ? { ...h, "X-Deskbar-Token": token } : h);

  async function api(path, body) {
    const res = await fetch(path, body === undefined ? { headers: headers() } : {
      method: "POST", headers: headers({ "Content-Type": "application/json" }), body: JSON.stringify(body),
    });
    const data = await res.json().catch(() => ({}));
    if (!res.ok) throw new Error(data.error || res.statusText);
    return data;
  }

  // ---- status line ------------------------------------------------------------
  let statusTimer = null;
  function status(text, kind = "") {
    const el = $("status");
    el.textContent = text;
    el.className = kind;
    clearTimeout(statusTimer);
    if (kind === "ok") statusTimer = setTimeout(() => { el.textContent = ""; el.className = ""; }, 2500);
  }

  let S = null; // current settings, as the server last sent them
  async function save(patch, what = "Saved") {
    status("Saving…");
    try {
      const r = await api("/api/settings", patch);
      S = r.settings;
      render();
      status(`${what} · the bar updates in a few seconds`, "ok");
      return true;
    } catch (e) {
      status(e.message, "err");
      render(); // put the controls back to what's really saved
      return false;
    }
  }

  // ---- search boxes (teams and places) -----------------------------------------
  function searchBox({ input, list, url, row, pick, empty }) {
    let timer = null, seq = 0, items = [], active = -1;
    const draw = () => {
      list.innerHTML = items.length
        ? items.map((it, i) => `<li role="option" data-i="${i}" aria-selected="${i === active}">${row(it)}</li>`).join("")
        : (input.value.trim().length >= 2 && !timer ? `<li class="none">${esc(empty)}</li>` : "");
    };
    const choose = (i) => {
      const it = items[i];
      if (!it) return;
      items = []; active = -1; input.value = ""; draw();
      pick(it);
    };
    input.addEventListener("input", () => {
      clearTimeout(timer);
      const q = input.value.trim();
      if (q.length < 2) { items = []; timer = null; draw(); return; }
      timer = setTimeout(async () => {
        const mine = ++seq;
        try {
          const r = await api(`${url}?q=${encodeURIComponent(q)}`);
          if (mine !== seq) return;
          items = r.results; active = items.length ? 0 : -1;
        } catch (e) {
          if (mine !== seq) return;
          items = []; status(e.message, "err");
        }
        timer = null;
        draw();
      }, 300);
    });
    input.addEventListener("keydown", (e) => {
      if (e.key === "ArrowDown" || e.key === "ArrowUp") {
        e.preventDefault();
        if (!items.length) return;
        active = (active + (e.key === "ArrowDown" ? 1 : -1) + items.length) % items.length;
        draw();
      } else if (e.key === "Enter") {
        e.preventDefault();
        choose(active);
      } else if (e.key === "Escape") {
        items = []; input.value = ""; draw();
      }
    });
    list.addEventListener("click", (e) => {
      const li = e.target.closest("li[data-i]");
      if (li) choose(+li.dataset.i);
    });
  }

  searchBox({
    input: $("team-q"), list: $("team-results"), url: "/api/search/teams", empty: "No team found",
    row: (t) => `${t.logo ? `<img src="${esc(t.logo)}" alt="" loading="lazy">` : ""}<span>${esc(t.name)}</span><span class="sub">${esc(t.league_name)}</span>`,
    pick: (t) => save({ football: { team: t.name, team_id: t.id, league: t.league } }, `Following ${t.name}`),
  });
  searchBox({
    input: $("loc-q"), list: $("loc-results"), url: "/api/search/places", empty: "No place found",
    row: (p) => `<span>${esc(p.name)}</span><span class="sub">${esc(p.where)}</span>`,
    pick: (p) => save({ location: { name: p.name, lat: p.lat, lon: p.lon, timezone: p.timezone || undefined } }, `Location set to ${p.name}`),
  });

  // ---- pet ------------------------------------------------------------------------
  const petCanvases = {};
  function buildPets(kinds) {
    $("pet-kinds").innerHTML = kinds.map((k) => `
      <button type="button" class="kind" role="radio" data-kind="${k}" aria-checked="false">
        <canvas width="128" height="128" aria-hidden="true"></canvas>${k[0].toUpperCase() + k.slice(1)}
      </button>`).join("");
    for (const btn of $("pet-kinds").querySelectorAll(".kind")) {
      petCanvases[btn.dataset.kind] = btn.querySelector("canvas").getContext("2d");
      btn.addEventListener("click", () => {
        if (S.pet.kind !== btn.dataset.kind) save({ pet: { kind: btn.dataset.kind, name: S.pet.name } }, "Pet changed");
      });
    }
  }
  function animatePets(t) {
    if (window.Sprites && S) {
      for (const [kind, ctx] of Object.entries(petCanvases)) {
        window.Sprites.drawPet(ctx, kind, kind === S.pet.kind ? "happy" : "ok", t / 1000);
      }
    }
    requestAnimationFrame(animatePets);
  }
  $("pet-name").addEventListener("change", () => {
    const name = $("pet-name").value.trim();
    if (name && name !== S.pet.name) save({ pet: { kind: S.pet.kind, name } }, `Hello, ${name}`);
    else $("pet-name").value = S.pet.name;
  });

  // ---- screens ----------------------------------------------------------------------
  const SCREEN_NAMES = {
    home: "Home (clock and weather)", muse: "Muse", claude: "Claude light", football: "Football",
    music: "Music", pet: "Pet", focus: "Focus timer", planes: "Planes overhead", calendar: "Calendar",
  };
  let screenOrder = [];
  function drawScreens() {
    const on = new Set(S.screens);
    $("screens").innerHTML = screenOrder.map((name, i) => `
      <li class="${on.has(name) ? "" : "off"}" data-name="${name}">
        <label class="check name"><input type="checkbox" ${on.has(name) ? "checked" : ""}> ${esc(SCREEN_NAMES[name] || name)}</label>
        <button type="button" class="move quiet" data-dir="-1" aria-label="Move ${esc(name)} up" ${i === 0 ? "disabled" : ""}>↑</button>
        <button type="button" class="move quiet" data-dir="1" aria-label="Move ${esc(name)} down" ${i === screenOrder.length - 1 ? "disabled" : ""}>↓</button>
      </li>`).join("");
  }
  $("screens").addEventListener("click", (e) => {
    const btn = e.target.closest("button.move");
    if (!btn) return;
    const name = btn.closest("li").dataset.name;
    const i = screenOrder.indexOf(name), j = i + +btn.dataset.dir;
    [screenOrder[i], screenOrder[j]] = [screenOrder[j], screenOrder[i]];
    saveScreens();
    requestAnimationFrame(() => $("screens").querySelector(`li[data-name="${name}"] button[data-dir="${btn.dataset.dir}"]`)?.focus());
  });
  $("screens").addEventListener("change", (e) => {
    if (e.target.type === "checkbox") saveScreens();
  });
  function saveScreens() {
    const on = new Set([...$("screens").querySelectorAll("li")].filter((li) => li.querySelector("input").checked).map((li) => li.dataset.name));
    const list = screenOrder.filter((n) => on.has(n));
    if (!list.length) { status("Keep at least one screen", "err"); drawScreens(); return; }
    save({ screens: list }, "Screens saved");
  }

  // ---- calendar -----------------------------------------------------------------------
  $("cal-add").addEventListener("submit", async (e) => {
    e.preventDefault();
    const url = $("cal-url").value.trim();
    if (!url) return;
    const keep = S.calendar.calendars.map((c) => ({ index: c.index }));
    if (await save({ calendar: { calendars: [...keep, { url }] } }, "Calendar added")) $("cal-url").value = "";
  });
  $("cal-list").addEventListener("click", (e) => {
    const btn = e.target.closest("button[data-index]");
    if (!btn) return;
    const keep = S.calendar.calendars.filter((c) => c.index !== +btn.dataset.index).map((c) => ({ index: c.index }));
    save({ calendar: { calendars: keep } }, "Calendar removed");
  });
  $("cal-holidays").addEventListener("change", (e) => save({ calendar: { holidays: e.target.checked } }));
  $("cal-alert").addEventListener("change", (e) => save({ calendar: { alert_minutes: +e.target.value } }));

  // ---- speaker --------------------------------------------------------------------------
  let devices = null;
  $("spk-find").addEventListener("click", async () => {
    const btn = $("spk-find");
    btn.disabled = true; btn.textContent = "Looking…";
    try {
      const r = await api("/api/speakers");
      devices = r.devices;
      drawSpeakers(r.using);
      status(devices.length ? `Found ${devices.length}` : "No speakers found on this network", devices.length ? "ok" : "err");
    } catch (e) {
      status(e.message, "err");
    } finally {
      btn.disabled = false; btn.textContent = "Find speakers";
    }
  });
  function drawSpeakers(using) {
    if (!devices) { $("spk-list").innerHTML = ""; return; }
    $("spk-list").innerHTML = devices.map((d, i) => `
      <li class="pick ${d.name && d.name === S.speaker.name ? "using" : ""}" data-i="${i}" tabindex="0" role="button">
        <span class="grow">${esc(d.name || d.instance || "Speaker")}</span>
        <span class="sub">${esc(d.model || "")}${d.host ? " · " + esc(d.host) : ""}${d.host && d.host === using ? " · in use" : ""}</span>
      </li>`).join("");
  }
  function pickSpeaker(li) {
    const d = devices[+li.dataset.i];
    if (d && d.name) save({ speaker: { name: d.name, host: "" } }, `Using ${d.name}`);
  }
  $("spk-list").addEventListener("click", (e) => { const li = e.target.closest("li[data-i]"); if (li) pickSpeaker(li); });
  $("spk-list").addEventListener("keydown", (e) => {
    const li = e.target.closest("li[data-i]");
    if (li && (e.key === "Enter" || e.key === " ")) { e.preventDefault(); pickSpeaker(li); }
  });
  $("spk-auto").addEventListener("click", () => save({ speaker: { name: "", host: "" } }, "Using the first speaker found"));
  $("chimes-on").addEventListener("change", (e) => save({ speaker: { chimes: e.target.checked } }));
  $("spotify-on").addEventListener("change", (e) => save({ spotify: { enabled: e.target.checked } }));
  $("mic-on").addEventListener("change", (e) => save({ music: { mic: e.target.checked } }));
  const CHIME_NAMES = { goal: "Goals", focus: "Focus done", claude_needs_you: "Claude needs you", claude_done: "Claude finished", meeting: "Meetings" };
  $("chime-events").addEventListener("change", () => {
    const events = [...$("chime-events").querySelectorAll("input:checked")].map((i) => i.value);
    save({ speaker: { chime_events: events } });
  });

  // ---- focus, planes, weather -------------------------------------------------------------
  const opts = (vals, unit) => vals.map((v) => `<option value="${v}">${v} ${unit}</option>`).join("");
  $("focus-work").innerHTML = opts([15, 20, 25, 30, 45, 50, 60, 90], "min");
  $("focus-break").innerHTML = opts([3, 5, 10, 15, 20], "min");
  const saveFocus = () => save({ focus: { work_min: +$("focus-work").value, break_min: +$("focus-break").value, flip: $("focus-flip").checked } });
  $("focus-flip").addEventListener("change", saveFocus);
  $("focus-work").addEventListener("change", saveFocus);
  $("focus-break").addEventListener("change", saveFocus);
  $("planes-radius").addEventListener("change", (e) => save({ planes: { radius_nm: +e.target.value } }));
  $("weather-on").addEventListener("change", (e) => save({ weather: { enabled: e.target.checked } }));

  // a <select> may not have the saved value as an option (set by hand in the file): add it
  function setSelect(sel, value, unit) {
    if (![...sel.options].some((o) => +o.value === +value)) {
      sel.insertAdjacentHTML("beforeend", `<option value="${value}">${value} ${unit}</option>`);
    }
    sel.value = String(value);
  }

  // ---- render ---------------------------------------------------------------------------------
  function render() {
    if (!S) return;
    const fb = S.football;
    $("team-current").innerHTML = fb.team
      ? `<span>${esc(fb.team)}</span><span class="sub">${esc(fb.league_name || "")}</span><button type="button" class="danger" id="team-clear">Stop following</button>`
      : `<span class="sub">No team yet: the bar shows the big leagues instead.</span>`;
    $("team-clear")?.addEventListener("click", () => save({ football: { team: "" } }, "Not following a team"));

    for (const btn of $("pet-kinds").querySelectorAll(".kind")) btn.setAttribute("aria-checked", String(btn.dataset.kind === S.pet.kind));
    if (document.activeElement !== $("pet-name")) $("pet-name").value = S.pet.name;

    $("loc-current").innerHTML = `<span>${esc(S.location.name)}</span><span class="sub">${S.location.lat.toFixed(2)}, ${S.location.lon.toFixed(2)} · ${esc(S.timezone)}</span>`;
    setSelect($("planes-radius"), S.planes.radius_nm, "nm");
    $("weather-on").checked = S.weather.enabled;

    const all = S.choices.screens;
    screenOrder = [...S.screens, ...all.filter((n) => !S.screens.includes(n))];
    drawScreens();

    $("cal-list").innerHTML = S.calendar.calendars.length
      ? S.calendar.calendars.map((c) => `<li><span class="grow">${esc(c.label)}</span><button type="button" class="danger" data-index="${c.index}">Remove</button></li>`).join("")
      : `<li><span class="sub">No calendar connected yet</span></li>`;
    $("cal-holidays").checked = S.calendar.holidays;
    setSelect($("cal-alert"), S.calendar.alert_minutes, "min before");

    $("spk-current").innerHTML = S.speaker.name
      ? `<span>${esc(S.speaker.name)}</span>`
      : S.speaker.host ? `<span>${esc(S.speaker.host)}</span>` : `<span class="sub">The first Google Home found</span>`;
    drawSpeakers(null);
    $("chimes-on").checked = S.speaker.chimes;
    $("spotify-on").checked = S.spotify.enabled;
    $("mic-on").checked = S.music ? S.music.mic : true;
    $("chime-events").innerHTML = S.choices.chime_events.map((ev) => `
      <label class="check"><input type="checkbox" value="${ev}" ${S.speaker.chime_events.includes(ev) ? "checked" : ""} ${S.speaker.chimes ? "" : "disabled"}> ${esc(CHIME_NAMES[ev] || ev)}</label>`).join("");

    setSelect($("focus-work"), S.focus.work_min, "min");
    setSelect($("focus-break"), S.focus.break_min, "min");
    $("focus-flip").checked = S.focus.flip !== false;
  }

  // ---- pairing a bar -------------------------------------------------------------
  // A bar that found this Mac on the network asks to pair and shows a code; it
  // only gets the token once somebody here presses Allow for that code.
  async function checkPairing() {
    let list = [];
    try { list = (await api("/api/pair/pending")).pending || []; } catch (e) { /* not fatal */ }
    const box = $("sec-pair");
    box.hidden = !list.length;
    const html = list.map((p) => `
      <li>
        <span class="pair-code">${esc(p.code)}</span>
        <span class="sub">${esc(p.name)} at ${esc(p.ip)}, ${p.age_s < 60 ? "just now" : Math.round(p.age_s / 60) + " min ago"}</span>
        <button class="allow" data-code="${esc(p.code)}" data-allow="1">Allow</button>
        <button class="quiet" data-code="${esc(p.code)}" data-allow="0">Not this one</button>
      </li>`).join("");
    if ($("pair-list").innerHTML !== html) $("pair-list").innerHTML = html;
  }
  $("pair-list").addEventListener("click", async (e) => {
    const b = e.target.closest("button[data-code]");
    if (!b) return;
    const allow = b.dataset.allow === "1";
    b.disabled = true;
    try {
      await api("/api/pair/decide", { code: b.dataset.code, allow });
      status(allow ? "Bar allowed. It connects in a few seconds." : "Request turned down", "ok");
    } catch (err) {
      status(err.message, "err");
    }
    checkPairing();
  });
  checkPairing();
  setInterval(checkPairing, 2000);

  // ---- your bar: battery, Wi-Fi, firmware ----------------------------------------
  const OTA_WORDS = {
    updated: "Updated to the new firmware.",
    rolled_back: "The new firmware didn't start, so the bar went back to the one before.",
    bad_download: "The download didn't arrive whole. The bar kept its firmware.",
    bad_image: "That build didn't look right to the bar. It kept its firmware.",
    not_deskbar: "That build isn't Deskbar firmware. The bar kept its own.",
    download: "The bar couldn't download the build.",
    flash: "The bar couldn't write the build to its memory.",
    too_big: "That build is too big for the bar.",
    no_memory: "The bar ran out of memory while updating.",
  };
  const ago = (s) => s < 60 ? "a moment ago" : s < 3600 ? `${Math.round(s / 60)} min ago` : `${Math.round(s / 3600)} h ago`;
  const span = (s) => s == null ? "" : s < 3600 ? `${Math.round(s / 60)} min` : s < 172800 ? `${Math.round(s / 3600)} h` : `${Math.round(s / 86400)} days`;
  const lastHTML = new WeakMap();  // redraw only what changed, so a button doesn't vanish under the pointer
  const setHTML = (el, html) => { if (lastHTML.get(el) !== html) { lastHTML.set(el, html); el.innerHTML = html; } };
  async function checkBars() {
    let v;
    try { v = await api("/api/bars"); } catch (e) { return; }
    setHTML($("bar-list"), v.bars.length ? v.bars.map((b) => `
      <div class="bar-row">
        <div class="bar-head"><span class="dot ${b.online ? "on" : ""}"></span>${b.online ? "Connected" : "Last seen " + esc(ago(b.last_seen_s))}<span class="sub" style="font-weight:400;color:var(--muted)">${esc(b.ip)}</span></div>
        <div class="bar-facts">
          ${b.battery_pct != null ? `<span class="${b.battery_pct <= 15 ? "low" : ""}">Battery <b>${b.battery_pct}%</b> (${b.battery_v.toFixed(2)} V)</span>` : ""}
          ${b.wifi ? `<span>Wi-Fi <b>${esc(b.wifi)}</b> (${b.rssi} dBm)</span>` : ""}
          ${b.version ? `<span>Firmware <b>${esc(b.version)}</b> <span title="build id">${esc((b.fw || "").slice(0, 8))}</span></span>` : ""}
          ${b.uptime_s != null ? `<span>Up ${esc(span(b.uptime_s))}</span>` : ""}
        </div>
      </div>`).join("")
      : `<p class="help">No bar has connected yet. Once it's on your Wi-Fi and paired, it shows up here with its battery and Wi-Fi.</p>`);

    const box = $("fw-box");
    const bar = v.bars.find((b) => b.online) || v.bars[0];
    const build = v.build;
    let html = "";
    if (bar && bar.ota && OTA_WORDS[bar.ota]) {
      html += `<span class="sub ${bar.ota === "updated" ? "" : "err"}">${esc(OTA_WORDS[bar.ota])}</span>`;
    }
    if (v.pending) {
      html += `<span class="sub">Installing build ${esc(v.pending.slice(0, 8))}: the bar downloads it on its next check (every few seconds) and restarts.</span>
               <button class="quiet" data-fw="cancel">Cancel</button>`;
    } else if (bar && build && bar.fw && bar.fw !== build.id && bar.bad_fw !== build.id) {
      html += `<span class="sub">New firmware ready: <b>${esc(build.version)}</b>, built ${esc(build.built)} (${(build.size / 1048576).toFixed(1)} MB)</span>
               <button class="allow" data-fw="install">Install on the bar</button>`;
    } else if (bar && build && bar.bad_fw === build.id) {
      html += `<span class="sub">Build it again (idf.py build) to try another update.</span>`;
    }
    setHTML(box, html);
    box.hidden = !html;
  }
  $("fw-box").addEventListener("click", async (e) => {
    const b = e.target.closest("button[data-fw]");
    if (!b) return;
    b.disabled = true;
    try {
      await api("/api/firmware", { action: b.dataset.fw });
      status(b.dataset.fw === "install" ? "The bar will update in a few seconds" : "Update cancelled", "ok");
    } catch (err) {
      status(err.message, "err");
    }
    checkBars();
  });
  checkBars();
  setInterval(checkBars, 4000);

  (async () => {
    try {
      S = await api("/api/settings");
    } catch (e) {
      status(e.message === "token required" ? "Open the link the server printed (it has the token) once on this device" : e.message, "err");
      return;
    }
    buildPets(S.choices.pet_kinds);
    render();
    requestAnimationFrame(animatePets);
  })();
})();
