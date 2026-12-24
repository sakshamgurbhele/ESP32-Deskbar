// The control centre. Talks to the bar (webapi.c) or, on the website, to a pretend one.
import { load, Twin, PAGES, PETS, W, H } from './twin.js';

const DEMO = window.DESKBAR_DEMO;          // set by the website: {home: "../", files: {...}}
const FILES = DEMO?.files || { wasm: window.SIM || '/sim.wasm', medium: '/medium.ttf', bold: '/bold.ttf' };
const S = { prefs: {}, set: {}, bar: {}, now: null, online: true };
const $ = (q, at = document) => at.querySelector(q);
const clamp = (v, a, b) => Math.min(b, Math.max(a, v));
const wait = ms => new Promise(r => setTimeout(r, ms));

// -- building the page -----------------------------------------------------------------
const ICON = {
  now: '<path d="M4 12a8 8 0 1 0 2.4-5.7"/><path d="M4 4v4h4"/><path d="M12 8v4l3 2"/>',
  pages: '<rect x="3" y="5" width="18" height="6" rx="2"/><rect x="3" y="14" width="18" height="6" rx="2"/>',
  paw: '<ellipse class="f" cx="12" cy="16" rx="5" ry="4"/><circle class="f" cx="6" cy="10.5" r="2"/><circle class="f" cx="10" cy="6.6" r="2.1"/><circle class="f" cx="14.4" cy="6.6" r="2.1"/><circle class="f" cx="18" cy="10.5" r="2"/>',
  moon: '<path d="M20 14.5A8.5 8.5 0 0 1 9.5 4 8.5 8.5 0 1 0 20 14.5z"/>',
  rules: '<path d="M4 7h9"/><path d="M4 17h5"/><path d="M13 17h7"/><path d="M17 7h3"/><circle cx="15" cy="7" r="2"/><circle cx="11" cy="17" r="2"/>',
  bar: '<rect x="2" y="8" width="20" height="8" rx="2.5"/><path d="M6 12h4"/>',
  home: '<path d="M4 11l8-7 8 7"/><path d="M6 10v9h12v-9"/>', calendar: '<rect x="4" y="5" width="16" height="15" rx="3"/><path d="M4 10h16"/><path d="M8.5 3v4"/><path d="M15.5 3v4"/>',
  weather: '<path d="M7 18a4 4 0 0 1-.4-8 5.5 5.5 0 0 1 10.6 1.2A3.4 3.4 0 0 1 17 18z"/>', claude: '<path d="M12 3v18"/><path d="M4.2 7.5l15.6 9"/><path d="M19.8 7.5l-15.6 9"/>',
  focus: '<circle cx="12" cy="13" r="8"/><path d="M12 9v4l2.5 1.8"/><path d="M9.5 2.5h5"/>', football: '<circle cx="12" cy="12" r="9"/><path d="M12 7.6l4 3-1.5 4.8h-5L8 10.6z"/><path d="M12 3v4.6"/><path d="M20.4 9.6L16 10.6"/><path d="M17.4 19l-2.9-3.6"/><path d="M6.6 19l2.9-3.6"/><path d="M3.6 9.6L8 10.6"/>',
  planes: '<path class="f" d="M21 12c0-1-1-1.6-2.2-1.6h-4L10 3.5H8l2.2 6.9H6.4L4.6 8H3l1.2 4L3 16h1.6l1.8-2.4h3.8L8 20.500h2l4.800-6.900h4C20 13.600 21 13 21 12z"/>',
  music: '<path d="M9 18V6l10-2v12"/><circle cx="6.500" cy="18" r="2.500"/><circle cx="16.500" cy="16" r="2.500"/>',
  battery: '<rect x="2.500" y="7.500" width="16" height="9" rx="2.500"/><path d="M21.500 11v2"/>', wifi: '<path d="M3 9.500a13 13 0 0 1 18 0"/><path d="M6.300 13a8.200 8.200 0 0 1 11.400 0"/><path d="M9.500 16.300a3.600 3.600 0 0 1 5 0"/><circle class="f" cx="12" cy="19.300" r="1.200"/>',
  play: '<path class="f" d="M8 5.200v13.600a.8.800 0 0 0 1.200.7l11-6.800a.8.800 0 0 0 0-1.400l-11-6.800A.8.800 0 0 0 8 5.200z"/>', pause: '<rect class="f" x="6.500" y="5" width="4" height="14" rx="1.300"/><rect class="f" x="13.500" y="5" width="4" height="14" rx="1.300"/>',
  next: '<path class="f" d="M5 6v12a.7.700 0 0 0 1.100.6L15 12.600a.7.700 0 0 0 0-1.200L6.100 5.400A.7.700 0 0 0 5 6z"/><rect class="f" x="16.500" y="5.200" width="2.600" height="13.600" rx="1.100"/>', prev: '<path class="f" d="M19 6v12a.7.700 0 0 1-1.100.6L9 12.600a.7.700 0 0 1 0-1.200l8.900-6a.7.700 0 0 1 1.100.6z"/><rect class="f" x="4.900" y="5.200" width="2.600" height="13.600" rx="1.100"/>',
  loud: '<path d="M4 10v4h3.500L12 18V6L7.500 10z"/><path d="M15.500 9.500a4 4 0 0 1 0 5"/><path d="M18 7a7.500 7.500 0 0 1 0 10"/>', mute: '<path d="M4 10v4h3.500L12 18V6L7.500 10z"/><path d="M16 9.500l5 5"/><path d="M21 9.500l-5 5"/>', stop: '<rect class="f" x="6.500" y="6.500" width="11" height="11" rx="2"/>',
  grip: '<circle class="f" cx="9" cy="6" r="1.500"/><circle class="f" cx="15" cy="6" r="1.500"/><circle class="f" cx="9" cy="12" r="1.500"/><circle class="f" cx="15" cy="12" r="1.500"/><circle class="f" cx="9" cy="18" r="1.500"/><circle class="f" cx="15" cy="18" r="1.500"/>',
  down: '<path d="M6 9.500l6 6 6-6"/>', check: '<path d="M5 12.500l4.500 4.500L19 7.500"/>', sun: '<circle cx="12" cy="12" r="4"/><path d="M12 3v2M12 19v2M3 12h2M19 12h2M5.600 5.600L7 7M17 17l1.400 1.400M18.400 5.600L17 7M7 17l-1.400 1.400"/>',
  heart: '<path d="M12 20s-7.500-4.600-7.500-10A4.200 4.200 0 0 1 12 7.400 4.200 4.200 0 0 1 19.500 10c0 5.400-7.500 10-7.500 10z"/>', zzz: '<path d="M5 5h6l-6 7h6"/><path d="M14 11h5l-5 6h5"/>', ball: '<circle cx="12" cy="12" r="8.500"/><path d="M4.500 8.500c5 1 9 4.500 10.500 11"/><path d="M9 4.300c5 1 9.500 5 11 10"/>',
  drop: '<path d="M12 3.500s6 6.400 6 10.700a6 6 0 0 1-12 0C6 9.900 12 3.500 12 3.500z"/>', stretch: '<path d="M4 17c4 0 5-9 9-9 3 0 3 4 7 4"/><path d="M17 9l3 3-3 3"/>', run: '<path d="M4 12h11"/><path d="M11 7l5 5-5 5"/><path d="M20 6v12"/>', bell: '<path d="M6 16.500V11a6 6 0 0 1 12 0v5.500l1.500 1.500h-15z"/><path d="M10 20.500a2.200 2.200 0 0 0 4 0"/>',
  turn: '<path d="M20 11a8 8 0 0 0-14-4.500L4 8.500"/><path d="M4 4v4.500h4.500"/><path d="M4 13a8 8 0 0 0 14 4.500l2-2"/><path d="M20 20v-4.500h-4.500"/>', power: '<path d="M12 4v8"/><path d="M7 7a7.500 7.500 0 1 0 10 0"/>', save: '<path d="M12 4v11"/><path d="M7.500 11L12 15.500 16.500 11"/><path d="M5 20h14"/>', open: '<path d="M12 15.500V4.500"/><path d="M7.500 9L12 4.500 16.500 9"/><path d="M5 20h14"/>',
  phone: '<rect x="7" y="3" width="10" height="18" rx="2.500"/><path d="M11 18h2"/>', bolt: '<path d="M13 3L5 13.500h6L10 21l8-10.500h-6z"/>', clock: '<circle cx="12" cy="12" r="8.500"/><path d="M12 7.500V12l3 2"/>', eye: '<path d="M2.500 12S6 5.500 12 5.500 21.500 12 21.500 12 18 18.500 12 18.500 2.500 12 2.500 12z"/><circle cx="12" cy="12" r="2.800"/>', idle: '<path d="M4 11l8-7 8 7"/><path d="M6 10v9h12v-9"/><path d="M10 19v-5h4v5"/>',
};
const icon = n => { const t = document.createElement('template'); t.innerHTML = `<svg class="i" viewBox="0 0 24 24" aria-hidden="true">${ICON[n]}</svg>`; return t.content.firstChild; };
function el(tag, props = {}, ...kids) {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(props || {})) {
    if (v == null || v === false) continue;
    if (k.startsWith('on')) e.addEventListener(k.slice(2), v);
    else if (k === 'class') e.className = v;
    else if (k === 'style') e.style.cssText = v;
    else if (k in e && !k.startsWith('aria') && typeof v !== 'string') e[k] = v;
    else e.setAttribute(k, v === true ? '' : v);
  }
  e.append(...kids.flat(9).filter(k => k != null && k !== false));
  return e;
}
let watchers = [];                         // what's on screen keeps itself up to date
const live = fn => (watchers.push(fn), fn(), fn);
const refresh = () => watchers.forEach(f => f());
let toastT;
function toast(text) {
  const t = $('.toast');
  t.textContent = text, t.classList.add('on');
  clearTimeout(toastT), toastT = setTimeout(() => t.classList.remove('on'), 2800);
}
function ask(title, text, yes, danger) {
  return new Promise(done => {
    const d = el('dialog', { 'aria-label': title }, el('h2', {}, title), el('p', {}, text),
      el('div', { class: 'btns' }, el('button', { class: 'btn', onclick: () => d.close() }, 'Cancel'), el('button', { class: 'btn ' + (danger ? 'danger' : 'main'), onclick: () => d.close('yes') }, yes)));
    d.addEventListener('close', () => (d.remove(), done(d.returnValue === 'yes')));
    document.body.append(d), d.showModal();
  });
}

// -- the bar -----------------------------------------------------------------------------
class Refused extends Error { constructor(status, body) { super(body?.error || 'The bar said no'), this.status = status, this.body = body; } }
const bar = DEMO ? null : {
  async ask(path, body, ms = 7000) {
    const post = body !== undefined;
    const r = await fetch('/api/' + path, { method: post ? 'POST' : 'GET', headers: post ? { 'Content-Type': 'application/json', 'X-Deskbar': '1' } : {}, body: post ? JSON.stringify(body) : undefined, signal: AbortSignal.timeout?.(ms) });
    if ((r.headers.get('content-type') || '').startsWith('application/octet')) return r.arrayBuffer();
    const j = await r.json().catch(() => ({}));
    if (!r.ok) throw new Refused(r.status, j);
    return j;
  },
  hello: () => bar.ask('hello'), pair: () => bar.ask('pair', {}), login: code => bar.ask('login', { code }), state: () => bar.ask('state'), now: () => bar.ask('now'),
  set: v => bar.ask('set', v), act: v => bar.ask('do', v), speakers: () => bar.ask('speakers', undefined, 12000).then(j => j.speakers), live: () => bar.ask('live'), cover: () => bar.ask('cover'), crest: i => bar.ask('crest/' + i),
};

// The website's pretend bar: the copy on the page is all there is, and your browser keeps the settings.
function pretend(t) {
  const KEEP = 'deskbar-demo', set = { town: 'Lisbon', town_ok: true, team: 'Bayside', team_ok: true, team_name: 'Bayside', speaker: '', calendar: true, flip: true, claude: true };
  let kept = {};
  try { kept = JSON.parse(localStorage.getItem(KEEP)) || {}; } catch { /* first visit, or a private window */ }
  t.set(kept.prefs || {}), Object.assign(set, kept.set);
  const keep = () => { try { localStorage.setItem(KEEP, JSON.stringify({ prefs: t.prefs(), set })); } catch { /* then it forgets */ } };
  const c = t.c, now = () => ({
    page: t.page, asleep: !!c.asleep(), off: false, utc: Date.now() / 1000, up: 93784, battery: 3.98, rssi: -51, light: c.asleep() ? t.prefs().bright_sleep : t.prefs().bright_day, fps: 24.1, heap: 41000, rev: 0, crests: 0,
    music: { speaker: true, where: 'Kitchen speaker', app: 'Music', ...SONGS[c.song_is()], state: c.player_is(0) ? 'PLAYING' : 'PAUSED', vol: c.player_is(3), next: true, prev: true, seek: true, muted: false, dur: c.player_is(2), pos: c.player_is(1), art: 100 + c.song_is() },
    timer: { phase: c.focus(0), paused: !!c.focus(1), left: c.focus(2), length: c.focus(3), minutes: c.focus(4), done: c.focus(5) },
    claude: { state: 0 }, weather: { ok: true, temp: 18, label: 'Partly cloudy' }, football: { ok: true }, calendar: { on: set.calendar }, planes: { ok: true },
  });
  return {
    pretend: true, now: async () => now(), state: async () => ({ prefs: t.prefs(), set: { ...set }, bar: { ip: '', wifi: 'Home', version: '2.0', guests: 1 }, now: now() }),
    speakers: async () => (await wait(900), ['Kitchen speaker', 'Living room', 'Bedroom']),
    async set(v) {
      for (const [k, x] of Object.entries(v)) if (k in set) set[k] = k === 'calendar' ? !!x : x;
      if (v.team != null) set.team_name = v.team;
      keep();
    },
    async act(v) {
      if (v.do === 'show') t.show(v.what);
      else if (v.do === 'music') { const i = ['toggle', 'next', 'prev', 'volume', 'mute', 'seek'].indexOf(v.what); c.player(i, v.v || 0); }
      else if (v.do === 'timer') v.what === 'toggle' ? c.focus_toggle() : v.what === 'stop' ? c.focus_stop() : c.focus_minutes(v.v);
      else if (v.do === 'pet') t.pet(v.what);
      else if (v.do === 'sleep' || v.do === 'wake') c.sleep(v.do === 'sleep' ? 1 : 0);
      else if (v.do === 'try') t.banner(...TRY[v.what]);
      else if (v.do === 'reset') c.prefs_reset(), keep();
      else toast({ turn: 'On a real bar the picture would now be the other way up', restart: 'A real bar would restart now', setup: 'A real bar would open its Wi-Fi page now' }[v.do] || 'That needs a real bar');
    },
  };
}
const SONGS = [{ title: 'Slow Sun', artist: 'The Example Band' }, { title: 'Paper Boats', artist: 'Lina Moreau' }, { title: 'Night Tram', artist: 'Glasshouse' }, { title: 'Kites', artist: 'North Pier' }];

const TRY = { goal: ['goal', 'GOAL!', 'This is what a goal looks like'], event: ['event', 'Something soon', 'This is how it reminds you'], claude: ['claude', 'Claude needs you', 'Just showing you how it looks'], timer: ['focus', 'Nice work!', 'Take a few minutes off'] };

let B;                                      // whichever of the two
let waiting = {}, sending = 0, edits = 0, held = false, sendT, savedT;
addEventListener('pointerdown', () => (held = true), true), ['pointerup', 'pointercancel'].forEach(k => addEventListener(k, () => (held = false), true));
function change(prefs, other) {             // at once on this page, on the bar a moment later
  Object.assign(S.prefs, prefs), Object.assign(S.set, other);
  if (Object.keys(prefs).length) twin.set(prefs), art.stale();
  Object.assign(waiting, prefs, other), edits++;
  clearTimeout(sendT), sendT = setTimeout(send, 140);
  refresh();
}
async function send() {
  const v = waiting;
  waiting = {}, sending++;
  try {
    await B.set(v);
    S.saved = true, refresh(), clearTimeout(savedT), (savedT = setTimeout(() => ((S.saved = false), refresh()), 1500));
  } catch (e) {
    if (e.status === 401) return gate();
    toast(e.status ? e.message : "Couldn't reach the bar"), S.stale = true, poll(true);
  } finally { sending--; }
}
async function act(what) {
  if (!B.pretend && what.do === 'try') twin.banner(...TRY[what.what]);       // the copy joins in
  if (!B.pretend && what.do === 'pet' && twin.page === 'home') twin.pet(what.what);
  try { await B.act(what), poll(true); } catch (e) { e.status === 401 ? gate() : toast(e.status ? e.message : "Couldn't reach the bar"); }
}

// -- the copy of the bar at the top of the page --------------------------------------------
let kit, twin, studio, screen, mine = 0;     // mine: until when a touch here counts more than what the bar says
function start(canvas) {
  const ctx = canvas.getContext('2d', { alpha: false });
  canvas.width = twin.w, canvas.height = twin.h;
  let last = 0, n = 0;
  const still = matchMedia('(prefers-reduced-motion: reduce)');
  (function frame(t) {
    if (!canvas.isConnected) return;
    requestAnimationFrame(frame);
    const dt = Math.min(0.1, (t - last) / 1000);
    if (dt < (still.matches ? 0.09 : 0.012)) return;
    last = t;
    if (S.now?.music?.state === 'PLAYING' || B?.pretend) beat(twin, t / 1000);
    twin.step(dt).draw(ctx);
    if (n++ % 20 === 0) glow(canvas);
  })(0);
  const at = e => { const r = canvas.getBoundingClientRect(); return { x: clamp((e.clientX - r.left) / r.width, 0, 1) * W, y: clamp((e.clientY - r.top) / r.height, 0, 1) * H }; };
  let before;
  canvas.addEventListener('pointerdown', e => { canvas.setPointerCapture(e.pointerId), twin.finger(at(e)), mine = Date.now() + 60000, before = { page: twin.page, focus: focusNow() }; });
  canvas.addEventListener('pointermove', e => twin.held && twin.finger(at(e)));
  const up = async () => {
    if (!twin.held) return;
    twin.finger(null), mine = Date.now() + 2500;
    if (!B || B.pretend) return;
    const tap = twin.page === before.page;
    for (let i = 0; i < 40 && (await wait(40), twin.down || twin.c.busy()); i++);
    const f = focusNow(), b = before.focus;    // what your finger did to the copy, the real one does too
    if (twin.page !== before.page) act({ do: 'show', what: twin.page });
    else if (f.phase !== b.phase) act({ do: 'timer', what: f.phase ? 'toggle' : 'stop' });
    else if (f.paused !== b.paused) act({ do: 'timer', what: 'toggle' });
    else if (f.minutes !== b.minutes) act({ do: 'timer', what: 'minutes', v: f.minutes });
    else if (tap && twin.page === 'home' && twin.c.pet_act() === 5) act({ do: 'pet', what: 'love' });
  };
  canvas.addEventListener('pointerup', up), canvas.addEventListener('pointercancel', () => (twin.cancel(), mine = 0));
}
const focusNow = () => ({ phase: twin.c.focus(0), paused: twin.c.focus(1), minutes: twin.c.focus(4) });
function beat(t, s) {                       // something for the bars to do: the copy hears nothing
  const b = new Float32Array(t.c.memory.buffer, t.c.band(), 14), kick = Math.exp(-((s * 1.9) % 1) * 5);
  for (let i = 0; i < 14; i++) b[i] = clamp((0.85 * Math.exp(-i * 0.12) * (0.45 + 0.55 * kick) + 0.24 * Math.sin(s * (2.1 + i * 0.7) + i * 1.7) * Math.exp(-i * 0.05)) * 1.05, 0.02, 1);
  t.c.mic(1);
}
function glow(canvas) {                     // the light around the bar has the colour of its screen
  const d = twin.image.data;
  let r = 0, g = 0, b = 0, n = 0;
  for (let i = 0; i < d.length; i += 4 * 997) { const w = 0.15 + Math.max(d[i], d[i + 1], d[i + 2]) / 255; r += d[i] * w, g += d[i + 1] * w, b += d[i + 2] * w, n += w; }
  canvas.closest('.device').style.setProperty('--tint', [r, g, b].map(v => Math.round(v / n)).join(','));
}

// -- small pictures, painted by a second copy when nothing else is going on --------------------
const noon = () => { const tz = S.now?.tz ?? -new Date().getTimezoneOffset() * 60, day = Math.floor((Date.now() / 1000 + tz) / 86400); return day * 86400 + 12 * 3600 - tz; };
const art = {
  jobs: [], marks: new WeakMap(), version: 1, busy: false,
  stale() { this.version++, clearTimeout(this.t), this.t = setTimeout(() => this.again(), 260); },
  again() { document.querySelectorAll('canvas[data-shows]').forEach(c => this.paint(c)); },
  paint(c) { if (!this.jobs.includes(c)) this.jobs.push(c); if (!this.busy) this.busy = true, requestAnimationFrame(() => this.work()); },
  work() {
    const from = performance.now();
    while (this.jobs.length && performance.now() - from < 7) this.one(this.jobs.shift());
    this.jobs.length ? requestAnimationFrame(() => this.work()) : (this.busy = false);
  },
  one(c) {
    if (!c.isConnected || !studio) return;
    const what = JSON.parse(c.dataset.shows), key = this.version + c.dataset.shows;
    if (this.marks.get(c) === key) return;
    this.marks.set(c, key);
    const s = studio, utc = what.noon ? noon() : Date.now() / 1000;
    s.c.rules(0), s.set({ ...S.prefs, pages: PAGES.join(','), dots: 0, ...what.prefs });
    if (what.sleep) s.c.sleep(1); else s.c.sleep(0), s.go(what.page || 'home');
    if (!what.page && !what.sleep) s.go('home');
    for (let i = 0; i < (what.sleep ? 24 : 12); i++) beat(s, i * 0.31), s.step(0.1, utc);
    c.getContext('2d', { alpha: false }).putImageData(s.half(), 0, 0);
  },
  thumb(what, cls = '') { const c = el('canvas', { class: cls, width: W, height: H, 'data-shows': JSON.stringify(what), 'aria-hidden': 'true' }); requestAnimationFrame(() => this.paint(c)); return c; },
};
function sprite(canvas, spec) {              // one pet on its own
  canvas.width = 320, canvas.height = 284;
  const g = canvas.getContext('2d');
  g.clearRect(0, 0, 320, 284), g.putImageData(studio.sprite(spec), 0, -52);
}

// -- keeping up with a real bar -----------------------------------------------------------------
let seen = { rev: -1, claude: -1, cover: 0, crests: 0 }, fails = 0, polling = false, pollT;
function grown(u32, n) {                     // n x n pixels of the bar's twice as large, for the copy
  const a = el('canvas', { width: n, height: n }), b = el('canvas', { width: n * 2, height: n * 2 }), d = new ImageData(n, n);
  u32.forEach((c, i) => { const al = c >>> 24 || 1; d.data[i * 4] = ((c >> 16) & 255) * 255 / al, d.data[i * 4 + 1] = ((c >> 8) & 255) * 255 / al, d.data[i * 4 + 2] = (c & 255) * 255 / al, d.data[i * 4 + 3] = c >>> 24; });
  a.getContext('2d').putImageData(d, 0, 0);
  const g = b.getContext('2d', { willReadFrequently: true });
  g.imageSmoothingQuality = 'high', g.drawImage(a, 0, 0, n * 2, n * 2);
  const o = g.getImageData(0, 0, n * 2, n * 2).data, r = new Uint32Array(n * n * 4);
  for (let i = 0; i < r.length; i++) { const al = o[i * 4 + 3] / 255; r[i] = ((o[i * 4 + 3] << 24) | ((o[i * 4] * al) << 16) | ((o[i * 4 + 1] * al) << 8) | (o[i * 4 + 2] * al)) >>> 0; }
  return { px: r, canvas: a };
}
function lend(t, arr) { const p = t.c.alloc(arr.byteLength); new Uint8Array(t.c.memory.buffer, p, arr.byteLength).set(new Uint8Array(arr.buffer, arr.byteOffset, arr.byteLength)); return p; }
const both = f => [twin, studio].forEach(t => t && f(t));
async function look() {                      // everything it knows, as it knows it
  const b = await B.live(), v = new DataView(b), head = v.getUint32(4, true), model = v.getUint32(8, true), view = v.getUint32(12, true);
  if (v.getUint32(0, false) !== 0x44424c31 || model !== twin.c.model_size() || view !== twin.c.view_size()) return;   // another version: the copy keeps what it has
  const ms = Number(v.getBigInt64(24, true));
  both(t => {
    new Uint8Array(t.c.memory.buffer, t.c.model(), model).set(new Uint8Array(b, head, model));
    new Uint8Array(t.c.memory.buffer, t.c.view(), view).set(new Uint8Array(b, head + model, view));
    t.c.model_done(), t.ms = ms;
  });
  const cover = v.getUint32(52, true);
  if (cover && cover !== seen.cover) {
    const c = await B.cover(), big = grown(new Uint32Array(c, 8), 140), tint = new Uint32Array(c, 4, 1)[0];
    both(t => t.c.art(cover, lend(t, big.px), tint)), seen.cover = cover, coverCanvas = big.canvas;
  }
  art.stale(), refresh();
}
let coverCanvas = null;
async function crests() {
  for (let i = 0; i < 12; i++) {
    const c = await B.crest(i).catch(() => null);
    if (!c) continue;
    const id = new TextDecoder().decode(new Uint8Array(c, 0, 12)).split('\0')[0], l = grown(new Uint32Array(c, 12, 72 * 72), 72).px, s = grown(new Uint32Array(c, 12 + 72 * 72 * 4, 18 * 18), 18).px;
    const all = new Uint32Array(l.length + s.length);
    all.set(l), all.set(s, l.length);
    both(t => (t.words(id), t.c.crest(i, lend(t, all))));
  }
  art.stale();
}
function follow(n) {                         // the copy does what the bar does
  if (B.pretend || Date.now() < mine || twin.held) return;
  const t = n.timer, c = twin.c;
  if (n.asleep !== !!c.asleep()) c.sleep(n.asleep ? 1 : 0);
  if (!n.asleep && n.page !== twin.page && !c.busy()) twin.show(n.page);
  if (t.phase !== c.focus(0) || t.paused !== !!c.focus(1) || t.minutes !== c.focus(4) || Math.abs(t.left - c.focus(2)) > 2) c.focus_put(t.phase, t.paused ? 1 : 0, t.left * 1000, t.length, t.minutes, t.done);
  c.battery(n.battery);
}
async function poll(soon) {
  if (polling) return;
  clearTimeout(pollT), polling = true;
  try {
    if (soon) await wait(120);
    const n = await B.now();
    if (S.online === false) S.stale = true;                       // it may have restarted meanwhile
    fails = 0, S.online = true, S.now = n, follow(n);
    if (!B.pretend) {
      const was = seen.rev, c = n.claude.state + n.claude.project;
      if (n.rev !== seen.rev || c !== seen.claude || (n.music.art && n.music.art !== seen.cover && n.music.art !== seen.asked)) seen.rev = n.rev, seen.claude = c, seen.asked = n.music.art, await look();
      if (n.crests !== seen.crests) seen.crests = n.crests, crests();
      if (was !== seen.rev && was >= 0) S.stale = true;           // perhaps from another browser
    }
    if (S.stale && !held && !sending && !Object.keys(waiting).length) await sync();
  } catch (e) {
    if (e.status === 401) { polling = false; return gate(); }
    if (++fails > 1) S.online = false;
  }
  polling = false, refresh();
  pollT = setTimeout(poll, document.hidden ? 8000 : S.online ? (B.pretend ? 500 : 1100) : 3000);
}
async function sync() {
  const before = edits, s = await B.state();
  if (before !== edits) return;              // you were faster: next time
  S.stale = false;
  S.prefs = s.prefs, S.set = s.set, S.bar = s.bar, S.now = s.now, S.online = true;
  twin.set(s.prefs), art.stale(), refresh();
}

// == the pieces ==================================================================================
const PAGE = {
  home: ['Home', 'The time, the sky outside, and your pet', '#5aa9ff'], calendar: ['Calendar', "What's next, from your own calendar", '#a78bfa'], weather: ['Weather', 'Now and the next three days', '#58b4ff'], claude: ['Claude', 'What Claude is doing on your laptop', '#e08763'],
  focus: ['Focus', 'Work for a while, then a break', '#ffb454'], football: ['Football', 'Your team, live, and the table', '#f0528a'], planes: ['Planes', "What's flying over right now", '#3ed1a0'], music: ['Music', 'The cover, the buttons, the beat', '#ff8a5c'],
};
const COAT = { cat: ['Ginger', 'Grey tabby', 'Black', 'Snow', 'Siamese', 'Calico'], dog: ['Golden', 'Chocolate', 'Patches', 'Black and tan', 'Husky', 'Spots'], fox: ['Red', 'Arctic', 'Silver', 'Fennec'], rabbit: ['Hazel', 'Snow', 'Grey', 'Tuxedo'] };
const SCENE = ['Hills', 'City', 'Seaside', 'Mountains'];
const P = () => S.prefs;
const shown = p => (P().pages || '').split(',').includes(p);

const card = (cls, title, ic, ...kids) => el('section', { class: 'card ' + cls }, title && el('h2', {}, ic && icon(ic), title), ...kids);
const hint = t => el('p', { class: 'hint' }, t);
function flip(label, on, set) {              // a switch
  const b = el('button', { class: 'switch', role: 'switch', 'aria-label': label, onclick: () => set(!on()) });
  live(() => b.setAttribute('aria-checked', !!on()));
  return b;
}
const toggle = (key, title, small, more) => el('div', { class: 'row' }, el('div', { class: 't' }, title, small && el('small', {}, small)), more, flip(title, () => P()[key], v => change({ [key]: v ? 1 : 0 })));
function choice(key, title, small, options) {
  const seg = el('div', { class: 'seg', role: 'radiogroup', 'aria-label': title }, options.map(([v, l]) => el('button', { role: 'radio', 'data-v': v, onclick: () => change({ [key]: v }) }, l)));
  arrows(seg), live(() => seg.childNodes.forEach(b => pick(b, +b.dataset.v === P()[key])));
  return el('div', { class: 'row wrap' }, el('div', { class: 't' }, title, small && el('small', {}, small)), seg);
}
const cap = s => s[0].toUpperCase() + s.slice(1);
const pick = (b, on) => (b.setAttribute('aria-checked', on), (b.tabIndex = on ? 0 : -1));
function arrows(group) {                     // radio buttons listen to the arrow keys
  group.addEventListener('keydown', e => {
    const d = { ArrowRight: 1, ArrowDown: 1, ArrowLeft: -1, ArrowUp: -1 }[e.key], all = [...group.querySelectorAll('[role=radio]')], i = all.indexOf(document.activeElement);
    if (!d || i < 0) return;
    e.preventDefault();
    const b = all[(i + d + all.length) % all.length];
    b.click(), b.focus();
  });
}
function slide(key, title, small, min, max, step, words, scale = v => v, back = v => v) {
  const id = 'r-' + key, out = el('output', { for: id }), r = el('input', { type: 'range', id, min, max, step, oninput: () => change({ [key]: Math.round(back(+r.value)) }) });
  live(() => { const v = P()[key], s = scale(v); if (document.activeElement !== r || Math.round(back(+r.value)) !== v) r.value = s; r.style.setProperty('--at', ((s - min) / (max - min)) * 100 + '%'), (out.textContent = words(v)), r.setAttribute('aria-valuetext', words(v)); });
  return el('div', { class: 'range' }, el('div', { class: 'top' }, el('label', { for: id }, title), out), r, small && el('small', {}, small));
}
const mmss = s => `${Math.floor(s / 60)}:${String(Math.floor(s % 60)).padStart(2, '0')}`;
const secs = v => (v < 60 ? `${v} seconds` : v % 60 ? `${Math.floor(v / 60)} min ${v % 60} s` : v === 60 ? '1 minute' : `${v / 60} minutes`);
const mins = v => (v === 1 ? '1 minute' : v < 120 ? `${v} minutes` : `${+(v / 60).toFixed(1)} hours`);
const clockOf = m => { const h = Math.floor(m / 60) % 24, n = String(m % 60).padStart(2, '0'); return P().clock12 ? `${h % 12 || 12}:${n} ${h < 12 ? 'am' : 'pm'}` : `${String(h).padStart(2, '0')}:${n}`; };
function word(key, title, small, placeholder, button, state) {   // a text you confirm
  const i = el('input', { type: 'text', placeholder, autocomplete: 'off', spellcheck: 'false', maxlength: 39, 'aria-label': title, enterkeyhint: 'done' });
  let dirty = false;
  const save = () => { const v = i.value.trim(); if (!v && key === 'town') return (dirty = false), i.blur(), refresh(); dirty = false, i.blur(), change({}, { [key]: v }), poll(true); };
  i.addEventListener('input', () => (dirty = true)), i.addEventListener('keydown', e => e.key === 'Enter' && save());
  const note = el('small');
  live(() => { if (!dirty && document.activeElement !== i) i.value = S.set[key] || ''; const [t, c] = state() || ['']; (note.textContent = t), (note.className = c || ''); });
  return el('div', { class: 'block' }, el('b', {}, title), small && el('small', {}, small), el('div', { class: 'field' }, i, el('button', { class: 'btn', onclick: save }, button)), note);
}

// -- Now ----------------------------------------------------------------------------------------
function now() {
  const cover = el('div', { class: 'cover' }), title = el('b'), who = el('div', { class: 'who' }), pp = el('button', { class: 'key big', onclick: () => act({ do: 'music', what: 'toggle' }) });
  const prev = el('button', { class: 'key', 'aria-label': 'Previous song', onclick: () => act({ do: 'music', what: 'prev' }) }, icon('prev')), next = el('button', { class: 'key', 'aria-label': 'Next song', onclick: () => act({ do: 'music', what: 'next' }) }, icon('next'));
  let volT, vols = 0;
  const vol = el('input', { type: 'range', min: 0, max: 100, step: 1, 'aria-label': 'Volume', oninput: () => { vols = Date.now(), paintVol(), clearTimeout(volT), (volT = setTimeout(() => act({ do: 'music', what: 'volume', v: vol.value / 100 }), 120)); } });
  const paintVol = () => vol.style.setProperty('--at', vol.value + '%'), where = el('span', { class: 'end' }), mute = el('button', { class: 'key small', onclick: () => act({ do: 'music', what: 'mute', v: S.now?.music?.muted ? 0 : 1 }) });
  let seeks = 0;
  const seek = el('input', { type: 'range', min: 0, max: 100, step: 1, 'aria-label': 'Where in the song', oninput: () => { seeks = Date.now(), paintSeek(); }, onchange: () => { seeks = Date.now(), act({ do: 'music', what: 'seek', v: +seek.value }); } }), gone = el('span'), all = el('span');
  const paintSeek = () => { seek.style.setProperty('--at', (seek.value / (seek.max || 1)) * 100 + '%'), (gone.textContent = mmss(+seek.value)), (all.textContent = mmss(+seek.max)), seek.setAttribute('aria-valuetext', mmss(+seek.value)); };
  const music = card('half', 'Music', 'music', el('div', { class: 'music' }, cover, el('div', { style: 'min-width:0' }, title, who, el('div', { class: 'keys' }, prev, pp, next))), el('div', { class: 'vol' }, gone, seek, all), el('div', { class: 'vol' }, mute, vol));
  $('h2', music).append(where);
  let art_;
  live(() => {
    const m = S.now?.music || {}, on = m.state === 'PLAYING', any = !!m.title || on;
    title.textContent = m.title || (on ? 'Playing over Bluetooth' : m.speaker ? 'Nothing is playing' : 'No speaker found yet'), who.textContent = m.artist || (any ? '' : 'Play something on your Google Home and it shows here');
    who.style.whiteSpace = any ? '' : 'normal';
    where.textContent = m.where || '';
    pp.replaceChildren(icon(on ? 'pause' : 'play')), pp.setAttribute('aria-label', on ? 'Pause' : 'Play');
    pp.disabled = !any, prev.disabled = !any || !m.prev, next.disabled = !any || !m.next, vol.disabled = !m.speaker;
    if (Date.now() - vols > 2500) vol.value = Math.round((m.vol || 0) * 100), paintVol();
    seek.parentNode.hidden = !(m.dur > 0), seek.disabled = !m.seek;
    if (Date.now() - seeks > 2500 && m.dur > 0) (seek.max = Math.round(m.dur)), (seek.value = Math.round(m.pos)), paintSeek();
    if (mute.dataset.k !== String(!!m.muted)) (mute.dataset.k = !!m.muted), mute.replaceChildren(icon(m.muted ? 'mute' : 'loud')), mute.setAttribute('aria-label', m.muted ? 'Sound on' : 'Mute');
    if (art_ !== (art_ = m.title + m.art + seen.cover)) {
      cover.replaceChildren(icon('music'));
      if (B.pretend) requestAnimationFrame(() => { const c = el('canvas', { width: 140, height: 140 }); studio.c.rules(0), studio.c.song(twin.c.song_is()), studio.set({ ...S.prefs, pages: PAGES.join(',') }), studio.go('music').run(0.8), c.getContext('2d').putImageData(studio.half(), -16, -12), cover.replaceChildren(c), art.stale(); });
      else if (coverCanvas && m.art && m.art === seen.cover) { const c = el('canvas', { width: 140, height: 140 }); c.getContext('2d').drawImage(coverCanvas, 0, 0), cover.replaceChildren(c); }
    }
  });

  const R = 48, L = 2 * Math.PI * R, ring = el('div');
  ring.innerHTML = `<svg class="dial" viewBox="0 0 116 116" aria-hidden="true"><circle cx="58" cy="58" r="${R}"/><circle class="on" cx="58" cy="58" r="${R}" stroke-dasharray="${L}"/></svg>`;
  const num = el('div', { class: 'num' }), what = el('div', { class: 'who hint' }), go = el('button', { class: 'btn main sm', onclick: () => act({ do: 'timer', what: 'toggle' }) }), stop = el('button', { class: 'btn sm', onclick: () => act({ do: 'timer', what: 'stop' }) }, 'Stop');
  const lens = el('div', { class: 'btns', style: 'margin-top:16px' });
  live(() => {
    const t = S.now?.timer || { left: 0, length: 1 }, f = t.phase ? t.left / t.length : 1;
    num.textContent = mmss(t.left);
    what.textContent = t.phase === 2 ? 'Break' : t.paused ? 'Paused' : t.phase ? 'Working' : t.done ? `${t.done} done today` : 'Ready when you are';
    $('.on', ring).style.strokeDashoffset = L * (1 - f), go.replaceChildren(icon(t.phase && !t.paused ? 'pause' : 'play'), t.phase ? (t.paused ? 'Carry on' : 'Pause') : 'Start'), (stop.hidden = !t.phase);
    const opts = [...new Set([P().focus_a, P().focus_b, P().focus_c])], key = opts + '|' + t.minutes + t.phase;
    if (lens.dataset.k !== key) lens.dataset.k = key, lens.replaceChildren(...opts.map(m => el('button', { class: 'btn sm' + (m === t.minutes ? ' main' : ''), disabled: !!t.phase, onclick: () => act({ do: 'timer', what: 'minutes', v: m }) }, `${m} min`)));
  });
  const timer = card('half', 'Focus timer', 'focus', el('div', { class: 'ring', style: 'margin-top:10px' }, ring, el('div', {}, num, what, el('div', { class: 'btns', style: 'margin-top:10px' }, go, stop))), lens);

  const thumbs = el('div', { class: 'thumbs', style: 'margin-top:12px' });
  live(() => {
    if (thumbs.dataset.k !== P().pages) thumbs.dataset.k = P().pages, thumbs.replaceChildren(...P().pages.split(',').map(p => el('button', { class: 'thumb', 'data-p': p, onclick: () => (act({ do: 'show', what: p }), !B.pretend && (mine = Date.now() + 900, twin.show(p))) }, art.thumb({ page: p }), el('span', {}, icon(p), PAGE[p][0]))));
    thumbs.childNodes.forEach(b => b.setAttribute('aria-pressed', !S.now?.asleep && b.dataset.p === S.now?.page));
  });
  const nightB = el('button', { class: 'act', onclick: () => act({ do: S.now?.asleep ? 'wake' : 'sleep' }) });
  live(() => nightB.replaceChildren(icon(S.now?.asleep ? 'sun' : 'moon'), S.now?.asleep ? 'Wake up' : 'Good night'));
  const petAct = (what, ic, label) => el('button', { class: 'act', onclick: () => act({ do: 'pet', what }) }, icon(ic), label);
  const petT = el('span');
  live(() => (petT.textContent = P().name || `Your ${PETS[P().pet || 0]}`));
  return el('div', { class: 'view' }, el('h1', {}, 'Right now'), el('p', { class: 'lead' }, 'Touch the bar above just like the real one, or use the buttons here.'),
    el('div', { class: 'grid' },
      card('', 'Show a page', 'pages', thumbs), music, timer,
      el('section', { class: 'card' }, el('h2', {}, icon('paw'), petT), hint('They do what they like, but they do listen sometimes.'), el('div', { class: 'acts' }, petAct('love', 'heart', 'Stroke'), petAct('play', 'ball', 'Play'), petAct('run', 'run', 'Run'), petAct('wash', 'drop', 'Wash'), petAct('stretch', 'stretch', 'Stretch'), petAct('nap', 'zzz', 'Nap'), nightB))));
}

// -- Pages --------------------------------------------------------------------------------------------
const INSIDE = {
  home: () => [choice('clock12', 'Clock', '', [[0, '24-hour'], [1, '12-hour']]), el('div', { class: 'row' }, el('div', { class: 't' }, 'Who lives here, and where', el('small', {}, 'Four animals, twenty coats, four places')), el('button', { class: 'btn sm', onclick: () => open('pet') }, 'Choose'))],
  calendar: () => {
    const i = el('input', { type: 'text', inputmode: 'url', placeholder: 'https://calendar.google.com/…/basic.ics', autocomplete: 'off', spellcheck: 'false', 'aria-label': 'Secret address in iCal format' }), note = el('small'), off = el('button', { class: 'btn danger', onclick: async () => (await ask('Take your calendar off the bar?', 'The bar forgets the link. Holidays stay.', 'Take it off', true)) && (change({}, { calendar: '' }), (S.set.calendar = false), refresh()) }, 'Take it off');
    let wrong = '';
    i.addEventListener('input', () => { wrong = '', refresh(); });
    const save = async () => { const v = i.value.trim(); if (!v) return; try { await B.set({ calendar: v }), (wrong = ''), (S.set.calendar = true), (i.value = ''), toast('The bar is reading your calendar now'), refresh(), poll(true); } catch (e) { (wrong = e.status ? e.message : "Couldn't reach the bar"), refresh(); } };
    i.addEventListener('keydown', e => e.key === 'Enter' && save());
    live(() => { (off.hidden = !S.set.calendar), (note.className = wrong || S.now?.calendar?.failed ? 'bad' : S.set.calendar ? 'good' : ''), (note.textContent = wrong ? wrong : S.now?.calendar?.failed ? "That link doesn't work. Copy it again?" : S.set.calendar ? 'Connected. The link stays on the bar and is never shown again.' : ''); });
    return [el('div', { class: 'block' }, el('b', {}, 'Your calendar'), el('small', {}, 'On a computer: Google Calendar, Settings, your calendar, Integrate calendar. Copy the secret address in iCal format. It works like a password: only the bar gets it.'), el('div', { class: 'field' }, i, el('button', { class: 'btn', onclick: save }, 'Connect'), off), note),
      toggle('holidays', 'Public holidays', 'Of the country your town is in'), slide('remind_min', 'Remind me before an event', '', 1, 60, 1, mins)];
  },
  weather: () => [word('town', 'Your town', 'For the weather, the planes and the clock.', 'Dublin', 'Save', () => S.now?.weather?.note ? [S.now.weather.note, 'bad'] : S.set.town_ok ? [S.set.zone ? `Found. Time zone ${S.set.zone.replace(/_/g, ' ')}.` : 'Found', 'good'] : ['Looking it up…']), choice('fahrenheit', 'Temperature', '', [[0, '°C'], [1, '°F']]), choice('miles', 'Wind and distances', '', [[0, 'Kilometres'], [1, 'Miles']])],
  claude: () => { const n = el('small'); live(() => (n.textContent = S.set.claude ? 'Your laptop is connected.' : 'Connect your laptop once: see the guide, The Claude light.')); return [el('div', { class: 'block' }, el('b', {}, 'Your laptop'), n), toggle('claude_line', 'A thin line on the other pages', 'In the colour of the lamp, while Claude works'), toggle('claude_limits', 'Show how much is left', 'Of the 5-hour and the weekly limit'), toggle('pop_claude', 'Tell me when Claude needs me', 'A pop-up on whatever page is showing')]; },
  focus: () => [slide('focus_a', 'First button', '', 1, 180, 1, mins), slide('focus_b', 'Second button', '', 1, 180, 1, mins), slide('focus_c', 'Third button', '', 1, 180, 1, mins), slide('break_min', 'The break after it', '', 0, 60, 1, v => (v ? mins(v) : 'Fits the work: 5 or 10')),
    el('div', { class: 'row' }, el('div', { class: 't' }, 'Face down starts it', el('small', {}, 'Lay the bar on its face to work, pick it up to pause')), flip('Face down starts it', () => S.set.flip, v => change({}, { flip: v }))), toggle('pop_timer', 'Tell me when the time is up')],
  football: () => [word('team', 'Your team', 'Any club in a league ESPN follows. Empty for none.', 'Bayside', 'Save', () => !S.set.team ? ['No team: the page shows the next matches'] : S.now?.football?.note ? [S.now.football.note, 'bad'] : S.set.team_ok ? [`Following ${S.set.team_name}`, 'good'] : ['Looking it up…']), toggle('pop_goal', 'Goals by your team', 'Pop up on every page'), toggle('pop_against', 'Goals against')],
  planes: () => [slide('radius', 'How far to look', '', 5, 100, 5, v => (P().miles ? `${Math.round(v * 1.151)} miles` : `${Math.round(v * 1.852)} km`))],
  music: () => {
    const list = el('div', { class: 'btns', style: 'margin-top:10px' }), find = el('button', { class: 'btn', onclick: async () => { find.disabled = true, find.textContent = 'Looking around…'; try { fill(await B.speakers()); } catch { toast("Couldn't look around. Try again?"); } find.disabled = false, find.textContent = 'Look again'; } }, 'Look for speakers');
    let names = [];
    const fill = n => { names = n, draw(), n.length || toast('No speakers answered. Are they on the same Wi-Fi?'); };
    const draw = () => list.replaceChildren(...[...new Set([...(S.set.speaker ? [S.set.speaker] : []), ...names])].map(n => el('button', { class: 'btn sm' + (n === S.set.speaker ? ' main' : ''), onclick: () => change({}, { speaker: n }) }, n)), names.length || S.set.speaker ? el('button', { class: 'btn sm' + (S.set.speaker ? '' : ' main'), onclick: () => change({}, { speaker: '' }) }, 'Any speaker') : find, names.length || S.set.speaker ? find : '');
    live(draw);
    const looks = el('div', { class: 'styles', role: 'radiogroup', 'aria-label': 'Picture of the sound', style: 'margin-top:10px' }, ['Bars', 'Wave', 'Lights'].map((n, i) => el('button', { class: 'thumb', role: 'radio', 'data-v': i, onclick: () => change({ visual: i }) }, art.thumb({ page: 'music', prefs: { visual: i } }), el('span', {}, n))));
    arrows(looks), live(() => looks.childNodes.forEach(b => pick(b, +b.dataset.v === P().visual)));
    return [el('div', { class: 'block' }, el('b', {}, 'Speaker'), el('small', {}, 'Which Google Home the buttons are for'), list), el('div', { class: 'block' }, el('b', {}, 'Picture of the sound'), looks), toggle('mic', 'Listen to the room', 'The picture follows what the bar hears. Sound is only drawn, never kept or sent.')];
  },
};
let openPage = null;
function pages() {
  const list = el('div', { class: 'pages', role: 'list' }), order = () => { const on = P().pages.split(','); return [...on, ...PAGES.filter(p => !on.includes(p))]; };
  const row = p => {
    const c = art.thumb({ page: p }, 'mini'), [name, text] = PAGE[p], fold = el('div', { class: 'in' }, ...INSIDE[p]());
    const grip = el('button', { class: 'grip', 'aria-label': `Move ${name}. Use the up and down arrows.`, onkeydown: e => { const d = { ArrowUp: -1, ArrowDown: 1 }[e.key]; if (d) e.preventDefault(), move(p, d); } }, icon('grip'));
    const more = el('button', { class: 'more', 'aria-expanded': 'false', onclick: () => { openPage = openPage === p ? null : p, refresh(); } }, 'Settings', icon('down'));
    const sw = p === 'home' ? el('span', { class: 'hint', title: 'The bar always has its home' }, 'Always') : flip(`Show ${name}`, () => shown(p), v => { const on = P().pages.split(',').filter(x => x !== p); change({ pages: (v ? [...on, p] : on).join(',') }), settle(); });
    const r = el('div', { class: 'page', role: 'listitem', 'data-p': p }, el('div', { class: 'head' }, grip, c, el('div', { class: 'name' }, el('b', {}, name), el('small', {}, text)), more, el('div', { class: 'ctl' }, sw)), el('div', { class: 'fold' }, el('div', {}, fold)));
    live(() => { r.classList.toggle('hid', !shown(p)), r.classList.toggle('open', openPage === p), more.setAttribute('aria-expanded', openPage === p), (grip.disabled = !shown(p)); });
    grip.addEventListener('pointerdown', e => drag(e, r));
    return r;
  };
  const glide = change_ => {                 // things slide to their new places
    const was = new Map([...list.children].map(r => [r, r.getBoundingClientRect().top]));
    change_();
    for (const [r, y] of was) { const d = y - r.getBoundingClientRect().top; if (d && !r.classList.contains('lift')) r.animate([{ transform: `translateY(${d}px)` }, { transform: 'none' }], { duration: 260, easing: 'cubic-bezier(.2,.8,.3,1)' }); }
  };
  const settle = () => glide(() => order().forEach(p => list.append($(`[data-p=${p}]`, list))));
  const move = (p, d) => { const on = P().pages.split(','), i = on.indexOf(p), j = i + d; if (i < 0 || j < 0 || j >= on.length) return; on.splice(j, 0, ...on.splice(i, 1)), change({ pages: on.join(',') }), settle(), $(`[data-p=${p}] .grip`, list).focus(); };
  function drag(e, r) {
    if (e.button || !shown(r.dataset.p)) return;
    e.preventDefault(), openPage = null, refresh();
    const grip = e.currentTarget, from = e.clientY, y0 = from + scrollY, top0 = r.offsetTop;
    let y = from, on = true;
    grip.setPointerCapture(e.pointerId), r.classList.add('lift');
    const go = m => (y = m.clientY);
    (function step() {
      if (!on) return;
      const roof = $('.stage').getBoundingClientRect().bottom + 30, floor = innerHeight - 100, push = y < Math.min(roof, from - 8) ? y - roof : y > Math.max(floor, from + 8) ? y - floor : 0;
      if (push) scrollBy(0, clamp(push / 6, -14, 14));      // the page moves along near its edges
      const top = top0 + y + scrollY - y0, mid = top + r.offsetHeight / 2, over = o => o && shown(o.dataset.p) && o.offsetTop + o.offsetHeight / 2;
      const up = r.previousElementSibling, down = r.nextElementSibling;       // the others make room: the one in your hand must stay where it is in the page, or it slips out
      if (up && mid < over(up)) glide(() => r.after(up)); else if (over(down) && mid > over(down)) glide(() => r.before(down));
      r.style.transform = `translateY(${top - r.offsetTop}px)`;
      requestAnimationFrame(step);
    })();
    const end = () => {
      on = false, grip.removeEventListener('pointermove', go), r.classList.remove('lift');
      const slid = r.style.transform, v = [...list.children].map(o => o.dataset.p).filter(shown).join(',');
      r.style.transform = '', r.animate([{ transform: slid }, { transform: 'none' }], { duration: 220, easing: 'cubic-bezier(.2,.8,.3,1)' });
      if (v !== P().pages) had = v, change({ pages: v });
    };
    grip.addEventListener('pointermove', go), grip.addEventListener('lostpointercapture', end, { once: true });
  }
  let had = P().pages;
  list.append(...order().map(row));
  live(() => { if (P().pages !== had && !$('.lift', list)) had = P().pages, [...list.children].map(o => o.dataset.p).join() !== order().join() && settle(); });
  return el('div', { class: 'view' }, el('h1', {}, 'Pages'), el('p', { class: 'lead' }, 'Drag them into the order you want to swipe through. Switch off what you never look at.'), list,
    el('div', { class: 'grid', style: 'margin-top:16px' }, card('', null, null, toggle('dots', 'Dots at the bottom', 'A little row that shows which page you are on'))));
}

// -- Pet ----------------------------------------------------------------------------------------------------
function pet() {
  const poses = [[2, 5], [0, 4], [5, 3.4], [3, 4], [2, 3], [1, 2.2]];
  const box = PETS.map((n, i) => { const c = el('canvas'); return { c, i, b: el('button', { class: 'petbox', role: 'radio', onclick: () => change({ pet: i, coat: 0 }) }, c, cap(n)) }; });
  const pets = el('div', { class: 'pets', role: 'radiogroup', 'aria-label': 'Animal' }, box.map(x => x.b)), coats = el('div', { class: 'coats', role: 'radiogroup', 'aria-label': 'Coat' }), coatName = el('span', { class: 'end' });
  arrows(pets), arrows(coats);
  let key = -1;
  live(() => {
    box.forEach(x => pick(x.b, x.i === P().pet));
    if (key !== P().pet) key = P().pet, coats.replaceChildren(...COAT[PETS[key]].map((n, i) => { const c = el('canvas'); requestAnimationFrame(() => sprite(c, { pet: key, coat: i, act: 2, t: 1.3, size: 1.4 })); return el('button', { class: 'coat', role: 'radio', 'aria-label': n, title: n, onclick: () => change({ coat: i }) }, c); }));
    coats.childNodes.forEach((b, i) => pick(b, i === P().coat)), (coatName.textContent = COAT[PETS[P().pet]][P().coat] || '');
  });
  const name = el('input', { type: 'text', maxlength: 12, placeholder: 'Biscuit', autocomplete: 'off', spellcheck: 'false', 'aria-label': 'Name', oninput: () => change({ name: name.value.normalize('NFD').replace(/[^ -~]|["\\]/g, '').slice(0, 12) }) });
  live(() => document.activeElement !== name && (name.value = P().name || ''));
  const places = el('div', { class: 'thumbs', role: 'radiogroup', 'aria-label': 'Place', style: 'margin-top:10px' }, SCENE.map((n, i) => el('button', { class: 'thumb', role: 'radio', 'data-v': i, onclick: () => (change({ scene: i }), S.now?.page !== 'home' && act({ do: 'show', what: 'home' })) }, art.thumb({ page: 'home', noon: 1, prefs: { scene: i } }), el('span', {}, n))));
  arrows(places), live(() => places.childNodes.forEach(b => pick(b, +b.dataset.v === P().scene)));
  const coatCard = card('', 'Coat', 'paw', coats);
  $('h2', coatCard).append(coatName), (coats.style.marginTop = '10px');
  const v = el('div', { class: 'view' }, el('h1', {}, 'Who lives on your bar'), el('p', { class: 'lead' }, 'Nobody needs feeding. Whoever you pick walks about, washes, naps, plays, and comes over when you touch the screen.'), pets,
    el('div', { class: 'grid', style: 'margin-top:16px' }, coatCard, card('', 'Name', 'heart', hint('It shows when you stroke them.'), el('div', { class: 'field', style: 'margin-top:0' }, name)), card('', 'Where they live', 'home', hint('With the sky of your own town: sunrise, sunset, clouds, rain and snow.'), places),
      card('', 'Moving the bar', 'turn', toggle('tilt', 'Tilt it and they slide', 'A little: they walk downhill. A lot: they hold on tight.'), toggle('knock', 'Knock on the desk to wake them', 'They lift their head and look who it was'))));
  let t0 = 0;                                // all four move, the chosen one the most
  (function frame(t) {
    if (!v.isConnected && t0) return;
    requestAnimationFrame(frame);
    if (t - t0 < 66 || document.hidden || !v.isConnected) return;
    t0 = t;
    box.forEach(({ c, i }) => {
      const on = i === P().pet, s = t / 1000 + i * 3.1;
      let u = s % poses.reduce((a, p) => a + p[1], 0), k = 0;
      while (on && u > poses[k][1]) u -= poses[k++][1];
      sprite(c, { pet: i, coat: on ? P().coat : 0, act: on ? poses[k][0] : 2, t: s, size: on && poses[k][0] < 2 ? 0.96 : 1.12 });
    });
  })(0);
  return v;
}

// -- Night -----------------------------------------------------------------------------------------------------
function night() {
  const NS = 'http://www.w3.org/2000/svg', C = 150, R = 118, at = m => { const a = (m / 1440) * 2 * Math.PI - Math.PI / 2; return [C + R * Math.cos(a), C + R * Math.sin(a)]; };
  const box = el('div', { class: 'clock' }), mid = el('div', { class: 'mid' }, el('b'), el('span'));
  box.innerHTML = `<svg viewBox="0 0 300 300"><defs><linearGradient id="ng" x1="0" y1="0" x2="1" y2="1"><stop stop-color="#7c6be0"/><stop offset="1" stop-color="#4d9dff"/></linearGradient></defs><circle cx="150" cy="150" r="${R}" fill="none" stroke="var(--card2)" stroke-width="34"/><g class="ticks"></g><path class="arc" fill="none" stroke="url(#ng)" stroke-width="34" stroke-linecap="round"/><g class="hand" data-k="sleep_from" tabindex="0" role="slider" aria-label="Goes to sleep" aria-valuemin="0" aria-valuemax="1439"><circle class="k" r="15" fill="#fff"/><path d="M4.500 2A6.500 6.500 0 0 1-3-6 6.500 6.500 0 1 0 4.500 2z" fill="#5a4fc0"/></g><g class="hand" data-k="sleep_to" tabindex="0" role="slider" aria-label="Wakes up" aria-valuemin="0" aria-valuemax="1439"><circle class="k" r="15" fill="#fff"/><circle r="4" fill="#f0a020"/><path d="M0-9v2.200M0 6.800V9M-9 0h2.200M6.800 0H9M-6.300-6.300l1.500 1.500M4.800 4.800l1.500 1.500M6.300-6.300L4.800-4.800M-4.800 4.800l-1.500 1.500" stroke="#f0a020" stroke-width="2" stroke-linecap="round"/></g></svg>`;
  box.append(mid);
  const ticks = $('.ticks', box), arc = $('.arc', box), hands = box.querySelectorAll('.hand');
  for (let i = 0; i < 24; i++) {
    const a = (i / 24) * 2 * Math.PI - Math.PI / 2, big = i % 6 === 0, l = document.createElementNS(NS, 'line');
    [['x1', C + 94 * Math.cos(a)], ['y1', C + 94 * Math.sin(a)], ['x2', C + (big ? 87 : 90) * Math.cos(a)], ['y2', C + (big ? 87 : 90) * Math.sin(a)], ['stroke', 'var(--faint)'], ['stroke-width', big ? 2.4 : 1.2], ['stroke-linecap', 'round']].forEach(([k, v]) => l.setAttribute(k, v)), ticks.append(l);
    if (big) { const t = document.createElementNS(NS, 'text'); t.dataset.h = i, t.setAttribute('x', C + 72 * Math.cos(a)), t.setAttribute('y', C + 72 * Math.sin(a) + 5), t.setAttribute('text-anchor', 'middle'), t.setAttribute('font-size', 13), t.setAttribute('fill', 'var(--faint)'), ticks.append(t); }
  }
  live(() => {
    const a = P().sleep_from, b = P().sleep_to, len = (b - a + 1440) % 1440, [x0, y0] = at(a), [x1, y1] = at(b);
    arc.setAttribute('d', len ? `M${x0} ${y0}A${R} ${R} 0 ${len > 720 ? 1 : 0} 1 ${x1} ${y1}` : ''), hands.forEach(h => { const v = P()[h.dataset.k], [x, y] = at(v); h.setAttribute('transform', `translate(${x} ${y})`), h.setAttribute('aria-valuenow', v), h.setAttribute('aria-valuetext', clockOf(v)); });
    $('b', mid).textContent = len ? `${Math.floor(len / 60)} h${len % 60 ? ' ' + (len % 60) : ''}` : 'Never', ($('span', mid).textContent = len ? 'of sleep' : 'same time twice');
    ticks.querySelectorAll('text').forEach(t => (t.textContent = P().clock12 ? ['12 am', '6 am', '12 pm', '6 pm'][t.dataset.h / 6] : t.dataset.h));
    box.style.opacity = P().sleep ? 1 : 0.4;
  });
  let grab = null;
  const minute = e => { const r = box.getBoundingClientRect(), a = Math.atan2(e.clientY - r.top - r.height / 2, e.clientX - r.left - r.width / 2) + Math.PI / 2; return (Math.round((a / 2 / Math.PI) * 96 + 96) % 96) * 15; };
  box.addEventListener('pointerdown', e => {
    const r = box.getBoundingClientRect(), d = Math.hypot(e.clientX - r.left - r.width / 2, e.clientY - r.top - r.height / 2) / (r.width / 2);
    if (d < 0.55) return;
    const m = minute(e), far = k => { const x = Math.abs(P()[k] - m); return Math.min(x, 1440 - x); };
    grab = far('sleep_from') <= far('sleep_to') ? 'sleep_from' : 'sleep_to', box.setPointerCapture(e.pointerId), change({ [grab]: m });
  });
  box.addEventListener('pointermove', e => grab && minute(e) !== P()[grab] && change({ [grab]: minute(e) }));
  box.addEventListener('pointerup', () => (grab = null)), box.addEventListener('pointercancel', () => (grab = null));
  hands.forEach(h => h.addEventListener('keydown', e => { const d = { ArrowRight: 5, ArrowUp: 5, ArrowLeft: -5, ArrowDown: -5, PageUp: 60, PageDown: -60 }[e.key]; if (d) e.preventDefault(), change({ [h.dataset.k]: (P()[h.dataset.k] + d + 1440) % 1440 }); }));
  const time = (key, label) => { const i = el('input', { type: 'time', onchange: () => { const [h, m] = i.value.split(':').map(Number); if (i.value) change({ [key]: h * 60 + m }); } }); live(() => { const v = P()[key]; if (document.activeElement !== i) i.value = `${String(Math.floor(v / 60)).padStart(2, '0')}:${String(v % 60).padStart(2, '0')}`; }); return el('label', {}, label, i); };
  const how = el('div', { class: 'styles', role: 'radiogroup', 'aria-label': 'At night', style: 'margin-top:12px' }, [[1, 'Night screen', 'Moon, stars, a small clock, everyone asleep', { sleep: 1 }], [2, 'Dark', 'The screen goes off. A touch brings it back', null], [0, 'Stay awake', 'Never sleeps, only dims', { page: 'home' }]].map(([v, n, t, s]) => el('button', { class: 'thumb', role: 'radio', 'data-v': v, onclick: () => change({ sleep: v }) }, s ? art.thumb(s) : el('canvas', { width: W, height: H, 'aria-hidden': 'true' }), el('span', {}, n), el('small', {}, t))));
  arrows(how), live(() => how.childNodes.forEach(b => pick(b, +b.dataset.v === P().sleep)));
  const nap = el('button', { class: 'btn', onclick: () => act({ do: S.now?.asleep ? 'wake' : 'sleep' }) });
  live(() => nap.replaceChildren(icon(S.now?.asleep ? 'sun' : 'moon'), S.now?.asleep ? 'Wake it up' : 'Try it now'));
  const pc = v => `${v}%`;
  return el('div', { class: 'view' }, el('h1', {}, 'Night'), el('p', { class: 'lead' }, 'It goes to sleep once nobody has touched it for a while and the music, the match, the timer and Claude are done.'),
    el('div', { class: 'grid' }, card('', null, null, el('div', { class: 'night' }, box, el('div', {}, el('div', { class: 'times' }, time('sleep_from', 'Goes to sleep'), time('sleep_to', 'Wakes up')), slide('sleep_after', 'After nobody touched it for', '', 0, 10, 1, secs, v => { const i = AFTER.findIndex(x => x >= v); return i < 0 ? 10 : i; }, i => AFTER[i]), el('div', { style: 'margin-top:8px' }, nap)))),
      card('', 'What it does then', 'moon', how), card('', 'Brightness', 'sun', slide('bright_day', 'By day', '', 10, 100, 5, pc), slide('bright_night', 'At night, when you use it', 'It lights up for a while when you touch it.', 3, 100, 1, pc), slide('bright_sleep', 'On the night screen', '', 1, 60, 1, pc))));
}
const AFTER = [15, 30, 60, 120, 180, 300, 600, 900, 1200, 1800, 3600];

// -- Rules --------------------------------------------------------------------------------------------------------
function rules() {
  const rule = (key, page, ic, title, text) => {
    const small = el('small'), r = el('div', { class: 'rule', style: `--c:${PAGE[page][2]}` }, el('div', { class: 'ic' }, icon(ic)), el('div', {}, el('b', {}, title), small), art.thumb({ page }), flip(title, () => P()[key] && shown(page), v => (v && !shown(page) ? change({ [key]: 1, pages: P().pages + ',' + page }) : change({ [key]: v ? 1 : 0 }))));
    live(() => { const on = P()[key] && shown(page); r.classList.toggle('off', !on), (small.textContent = shown(page) ? text() : `${PAGE[page][0]} is hidden, so this can't happen`); });
    return r;
  };
  const IDLE = [0, 5, 10, 15, 20, 30, 45, 60, 90, 120, 180, 240], near = v => { const i = IDLE.findIndex(x => x >= v); return i < 0 ? 11 : i; };
  const pop = (key, title, small, what) => toggle(key, title, small, el('button', { class: 'btn sm', onclick: () => act({ do: 'try', what }) }, icon('eye'), 'Show me'));
  return el('div', { class: 'view' }, el('h1', {}, 'When it changes by itself'), el('p', { class: 'lead' }, 'A page you swipe to stays there until one of these happens.'),
    el('div', { class: 'grid' }, card('', null, null,
      rule('auto_song', 'music', 'music', 'A song starts', () => `Opens Music. If you put it on Home yourself, songs leave it alone.`), rule('auto_claude', 'claude', 'claude', 'You ask Claude something', () => 'Opens Claude, every time you send a message.'),
      rule('auto_event', 'calendar', 'calendar', 'An event is about to start', () => `Opens Calendar ${mins(P().remind_min)} before, for ${secs(P().visit_s)}.`), rule('auto_match', 'football', 'football', 'Your match kicks off', () => 'Opens Football.')),
      card('half', 'How long', 'clock', slide('remind_min', 'Before an event', '', 1, 60, 1, mins), slide('visit_s', 'It shows an event for', '', 5, 120, 5, secs), slide('song_s', 'It shows a new song for', 'While Claude works. Then it goes back to Claude.', 5, 120, 5, secs), slide('idle_min', 'Nothing going on: back to Home after', 'Only on a page you did not pick yourself.', 0, 11, 1, v => (v ? mins(v) : 'Never'), near, i => IDLE[i])),
      card('half', 'Pop-ups', 'bell', pop('pop_goal', 'Goals by your team', '', 'goal'), pop('pop_against', 'Goals against', '', 'goal'), pop('pop_claude', 'Claude needs you', '', 'claude'), pop('pop_timer', 'The timer is done', '', 'timer'))));
}

// -- The bar --------------------------------------------------------------------------------------------------------
const VOLT = [[3.3, 0], [3.5, 8], [3.6, 16], [3.7, 34], [3.8, 54], [3.9, 70], [4.0, 84], [4.1, 95], [4.17, 100]];
const percent = v => { if (!v || v < 2.5) return null; for (let i = 1; i < VOLT.length; i++) if (v < VOLT[i][0]) { const [a, p] = VOLT[i - 1], [b, q] = VOLT[i]; return Math.max(0, Math.round(p + ((v - a) / (b - a)) * (q - p))); } return 100; };
const signal = r => (!r ? '' : r >= -55 ? 'Excellent' : r >= -67 ? 'Good' : r >= -75 ? 'Fair' : 'Weak');
const since = s => (s < 3600 ? `${Math.floor(s / 60)} min` : s < 86400 ? `${Math.floor(s / 3600)} h ${Math.floor((s % 3600) / 60)} min` : `${Math.floor(s / 86400)} d ${Math.floor((s % 86400) / 3600)} h`);
function theBar() {
  const fact = (ic, name, big, small) => { const b = el('b'), s = el('small'); live(() => { (b.textContent = big() ?? '–'), (s.textContent = small?.() || ''); }); return el('div', { class: 'fact' }, el('span', {}, icon(ic), name), b, s); };
  const n = () => S.now || {}, line = (title, small, ...btn) => el('div', { class: 'row' }, el('div', { class: 't' }, title, small && el('small', {}, small)), ...btn);
  const pickFile = el('input', { type: 'file', accept: '.json,application/json', hidden: true, onchange: async () => {
    try {
      let j; try { j = JSON.parse(await pickFile.files[0].text()); } catch { /* not even that */ }
      if (j?.deskbar !== 1 || !j.prefs) throw { status: 1, message: "That file isn't a copy of the bar's settings" };
      const old = Object.keys(S.prefs), prefs = Object.fromEntries(Object.entries(j.prefs).filter(([k]) => old.includes(k))), set = Object.fromEntries(Object.entries(j.set || {}).filter(([k]) => ['town', 'team', 'speaker', 'flip'].includes(k)));
      await B.set({ ...prefs, ...set }), twin.set(prefs), await sync(), toast('Your settings are back');
    } catch (e) { toast(e.status ? e.message : "Couldn't reach the bar"); }
    pickFile.value = '';
  } });
  const save = () => { const { town, team, speaker, flip } = S.set, b = new Blob([JSON.stringify({ deskbar: 1, saved: new Date().toISOString().slice(0, 10), prefs: S.prefs, set: { town, team, speaker, flip } }, null, 1)], { type: 'application/json' }), a = el('a', { href: URL.createObjectURL(b), download: 'deskbar-settings.json' }); a.click(), setTimeout(() => URL.revokeObjectURL(a.href), 1000); };
  const guests = el('small');
  live(() => (guests.textContent = S.bar.guests === 1 ? 'Only this browser may change things' : `${S.bar.guests} browsers may change things`));
  return el('div', { class: 'view' }, el('h1', {}, 'Your bar'), el('p', { class: 'lead' }, S.bar.version ? `Deskbar ${S.bar.version}` : ''),
    el('div', { class: 'facts' }, fact('battery', 'Battery', () => { const p = percent(n().battery); return p == null ? 'On USB' : `${p}%`; }, () => (n().battery > 2.5 ? `${n().battery.toFixed(2)} volts` : 'No battery in it')), fact('wifi', 'Wi-Fi', () => signal(n().rssi) || '–', () => S.bar.wifi), fact('clock', 'Running for', () => (n().up != null ? since(n().up) : null)), fact('bolt', 'Speed', () => (n().fps ? `${Math.round(n().fps)} a second` : '–'), () => 'pictures drawn')),
    el('div', { class: 'grid', style: 'margin-top:16px' },
      card('half', 'Do something', 'power', line('Turn the picture over', 'If it stands the other way up', el('button', { class: 'btn sm', onclick: () => act({ do: 'turn' }) }, icon('turn'), 'Turn')), line('Wi-Fi', 'Another network, or a new password', el('button', { class: 'btn sm', onclick: async () => (await ask('Open the Wi-Fi page?', 'The bar leaves your Wi-Fi and shows its own setup page. This control centre comes back once it is online again.', 'Open it')) && act({ do: 'setup' }) }, icon('wifi'), 'Set up')), line('Restart', 'Takes about ten seconds', el('button', { class: 'btn sm', onclick: async () => (await ask('Restart the bar?', 'It keeps everything you set.', 'Restart')) && act({ do: 'restart' }) }, icon('power'), 'Restart'))),
      card('half', 'Your settings', 'save', line('Keep a copy', 'Everything on these pages, without your calendar link', el('button', { class: 'btn sm', onclick: save }, icon('save'), 'Save')), line('Bring a copy back', '', el('button', { class: 'btn sm', onclick: () => pickFile.click() }, icon('open'), 'Open'), pickFile), line('Start again', 'Everything as it was on the first day', el('button', { class: 'btn sm danger', onclick: async () => (await ask('Set everything back?', 'Pages, pet, night and rules go back to how they were on the first day. Your Wi-Fi, town, team and calendar stay.', 'Set it back', true)) && (await act({ do: 'reset' }), await sync(), toast('Like new')) }, 'Reset'))),
      card('', 'Who may change things', 'phone', el('div', { class: 'row wrap' }, el('div', { class: 't' }, 'Paired browsers', guests), B.pretend ? '' : el('button', { class: 'btn sm', onclick: async () => { try { await bar.ask('logout', {}); } catch { /* gone anyway */ } gate(); } }, 'Forget this one'), el('button', { class: 'btn sm danger', onclick: async () => (await ask('Forget every browser?', 'All of them, this one too, need a new code from the bar.', 'Forget them', true)) && (await act({ do: 'forget' }), !B.pretend && gate()) }, 'Forget all')), hint('Hold a finger on the bar and choose Control centre to let another one in. Only browsers on your own Wi-Fi can reach the bar.'))));
}

// == putting it together ==============================================================================================
const VIEW = { now: ['Now', 'now', now], pages: ['Pages', 'pages', pages], pet: ['Pet', 'paw', pet], night: ['Night', 'moon', night], rules: ['Rules', 'rules', rules], bar: ['Bar', 'bar', theBar] };
const LOGO = '<svg viewBox="0 0 34 34" aria-hidden="true"><rect x="1" y="9" width="32" height="16" rx="5.500" fill="#12151c" stroke="#3a4152"/><rect x="3.500" y="11.500" width="27" height="11" rx="3.200" fill="#4f93d8"/><path d="M3.500 19.300c6-3 12 1.200 18-1 3.600-1.300 6.400-1 9 .200v1.300a3.200 3.200 0 0 1-3.200 3.200H6.700a3.200 3.200 0 0 1-3.200-3.200z" fill="#3d7f6b"/><path d="M19.600 21.700v-3.200l-1.200-1.300v-2.300l1.500 1h1.700l1.500-1v2.500l-.6 1 1.500 3.300z" fill="#f2a154"/><circle cx="8" cy="14.700" r="1.600" fill="#ffe7b0"/></svg>';
let view = 'now';
function open(v) { view = v, history.replaceState(null, '', '#' + v), paint(), scrollTo({ top: 0 }); }
let head = [];                                // what stays when the view changes keeps its watchers
function paint() {
  watchers = [...head];
  $('main').replaceChildren(VIEW[view][2]());
  document.querySelectorAll('.tabs button').forEach(b => (b.dataset.v === view ? b.setAttribute('aria-current', 'page') : b.removeAttribute('aria-current')));
  document.title = `${VIEW[view][0]} · Deskbar`;
}
function frame() {
  const brand = el('div', { class: 'brand' });
  brand.innerHTML = LOGO + '<div>Deskbar<small>Control centre</small></div>';
  screen = el('canvas', { role: 'img', 'aria-label': 'Your bar, live. Swipe and tap it like the real one.' });
  const shell = el('div', { class: 'shell' }, screen), pill = (cls, ic) => { const t = el('span'), p = el('span', { class: 'pill ' + cls }, ic ? icon(ic) : el('span', { class: 'dot' }), t); return [p, t]; };
  const [con, conT] = pill(''), [bat, batT] = pill('', 'battery'), [slp, slpT] = pill('', 'moon');
  watchers = [];
  live(() => {
    con.classList.toggle('bad', !S.online), con.classList.toggle('new', !!S.saved), (conT.textContent = !S.online ? "Can't reach the bar" : S.saved ? 'Saved' : B?.pretend ? 'A pretend bar' : 'Connected'), (con.title = S.bar.ip || '');
    const p = percent(S.now?.battery);
    (bat.hidden = p == null), (batT.textContent = p + '%'), (slp.hidden = !S.now?.asleep && !S.now?.off), (slpT.textContent = S.now?.face_down ? 'Face down' : S.now?.off ? 'Screen is off' : 'Asleep'), shell.classList.toggle('off', !!S.now?.off);
  });
  head = watchers;
  $('#app').replaceChildren(DEMO && window === window.top ? el('div', { class: 'demo' }, 'This is the real control centre, driving a pretend bar in your browser.', el('a', { href: DEMO.home || '../' }, 'Back to the website')) : '',
    el('aside', { class: 'side' }, brand, el('nav', { class: 'tabs', 'aria-label': 'Sections' }, Object.entries(VIEW).map(([k, [n, ic]]) => el('button', { 'data-v': k, onclick: () => open(k) }, icon(ic), n))), el('div', { class: 'foot' }, DEMO ? 'Your changes stay in this browser.' : 'The bar serves this page itself. Nothing leaves your Wi-Fi.')),
    el('div', { class: 'body' }, el('div', { class: 'wrap' }, el('header', { class: 'stage' }, el('div', { class: 'device' }, shell), el('div', { class: 'status', role: 'status' }, con, bat, slp)), el('main'))));
  start(screen), paint();
}
addEventListener('hashchange', () => { const v = location.hash.slice(1); if (VIEW[v] && v !== view && $('main')) view = v, paint(); });
document.addEventListener('visibilitychange', () => { if (!document.hidden && B && $('main')) clearTimeout(pollT), poll(); });

// -- the way in: a code from the bar's own screen ------------------------------------------------------------------------
let gated = false;
async function gate(message) {
  if (gated) return;
  gated = true, clearTimeout(pollT), B = null, S.now = null;
  twin.c.rules(1), twin.demo(), twin.c.sleep(0), twin.go('home');
  const canvas = el('canvas', { 'aria-hidden': 'true' }), msg = el('p', { class: 'msg', 'aria-live': 'polite' }), code = el('input', { class: 'code', inputmode: 'numeric', autocomplete: 'one-time-code', maxlength: 7, placeholder: '000000', 'aria-label': 'The code on the bar', oninput: () => { code.value = code.value.replace(/\D/g, '').slice(0, 6); if (code.value.length === 6) enter(code.value); } });
  const say = (t, bad) => { (msg.textContent = t), msg.classList.toggle('bad', !!bad); };
  const show = el('button', { class: 'btn main', onclick: async () => { show.disabled = true; try { await bar.pair(), say('Look at your bar: it shows six numbers for two minutes.'), code.focus(); } catch (e) { say(e.status ? e.message : "Couldn't reach the bar. Is it on?", true); } setTimeout(() => (show.disabled = false), 3000); } }, icon('bar'), 'Show the code on the bar');
  const enter = async c => {
    code.disabled = true, say('One moment…');
    try { await bar.login(c), gated = false, await begin(true); } catch (e) { (code.disabled = false), (code.value = ''), code.classList.add('no'), setTimeout(() => code.classList.remove('no'), 500), say(e.status ? e.message : "Couldn't reach the bar", true), code.focus(); }
  };
  document.title = 'Deskbar';
  $('#app').replaceChildren(el('div', { class: 'gate' }, el('div', { class: 'device' }, el('div', { class: 'shell' }, canvas)), el('h1', {}, "Let's connect to your bar"), el('p', { class: 'lead' }, 'Once for each phone or laptop. Type the code from its screen, or hold a finger on the bar, choose Control centre and scan what it shows.'), code, msg, show));
  start(canvas), say(message || '');
  code.focus({ preventScroll: true });
}
async function begin(fresh) {
  B = bar;
  if (fresh && /^\d+\.\d+\.\d+\.\d+$/.test(location.hostname)) {   // the bar's name stays when its number changes: carry on there
    try { await fetch('http://deskbar.local/api/hello', { mode: 'no-cors', signal: AbortSignal.timeout(2500) }); const { code } = await bar.ask('code', {}); location.replace(`http://deskbar.local/#${code}`); return; } catch { /* this phone doesn't know the name: stay */ }
  }
  twin.c.rules(0), twin.c.claude_reset(), (seen = { rev: -1, claude: -1, cover: 0, crests: 0 });
  await sync(), frame(), poll();
}

(async () => {
  document.body.insertAdjacentHTML('beforeend', '<div class="toast" role="status"></div>');
  const hash = location.hash.slice(1);
  if (VIEW[hash]) view = hash;
  try {
    kit = await load(FILES);
    const send_ = (what, v) => (B?.pretend || !B ? twin.c.player(['toggle', 'next', 'prev', 'volume', 'mute', 'seek'].indexOf(what), v) : act({ do: 'music', what, v }));
    twin = new Twin(kit, { onMusic: send_, onTodo: t => ({ turn: () => B && act({ do: 'turn' }), setup: () => B && open('bar'), pair: () => toast("You're already in it") })[t]?.() });
    studio = new Twin(kit, { seed: 5, onMusic() {} });
    twin.demo().run(1.5), studio.demo().run(0.5);
    if (DEMO) { B = pretend(twin), twin.c.player(-1, 0), await sync(), frame(), poll(); window.deskbar = twin; return; }
    if (/^\d{6}$/.test(hash)) {
      history.replaceState(null, '', location.pathname);
      try { await bar.login(hash), await begin(true); return; } catch (e) { if (e.status) { if (!(await bar.hello()).paired) return gate(e.message); } else throw e; }
    }
    (await bar.hello()).paired ? await begin() : await gate();
  } catch (e) {
    console.error(e);
    $('#app').innerHTML = '<div class="gate"><h1>The bar isn\'t answering</h1><p class="lead">Is it on, and on the same Wi-Fi as you? This page tries again by itself.</p></div>', setTimeout(() => location.reload(), 6000);
  }
})();
