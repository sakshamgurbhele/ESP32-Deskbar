// Talks to sim.wasm: the bar's own screens, drawn by the bar's own code.
export const PAGES = ['home', 'calendar', 'weather', 'claude', 'focus', 'football', 'planes', 'music'];
export const PETS = ['cat', 'dog', 'fox', 'rabbit'];
export const ACT = { walk: 0, run: 1, sit: 2, wash: 3, sleep: 4, love: 5, stretch: 6, hunt: 7, pounce: 8, slide: 9, shake: 10, dizzy: 11 };
export const CRITTER = { look: 0, walk: 1, run: 2, hop: 3, nap: 4, dance: 5, chase: 6, wave: 7, type: 8, call: 9, party: 10, sad: 11 };
export const MUSIC = ['toggle', 'next', 'prev', 'volume', 'mute', 'seek'];
export const W = 640, H = 172;

const kits = new Map();                   // the program and the fonts, fetched once however many bars there are
export function load(urls) {
  if (!kits.has(urls.wasm)) kits.set(urls.wasm, (async () => {
    const get = u => (u instanceof Uint8Array ? u : fetch(u).then(r => { if (!r.ok) throw new Error(`${u}: ${r.status}`); return r.arrayBuffer(); }).then(b => new Uint8Array(b)));
    const [wasm, medium, bold] = await Promise.all([get(urls.wasm), get(urls.medium), get(urls.bold)]);
    return { module: await WebAssembly.compile(wasm), medium, bold };
  })());
  return kits.get(urls.wasm);
}

export class Twin {
  constructor(kit, { seed = (Math.random() * 1e9) | 0, onMusic, onTodo } = {}) {
    const js = {
      sin: Math.sin, cos: Math.cos, acos: Math.acos, atan2: Math.atan2, exp: Math.exp, pow: Math.pow, fmod: (a, b) => a % b,
      music: (c, v) => (onMusic ? onMusic(MUSIC[c], v) : this.c.player(c, v)), todo: t => onTodo?.(['', 'setup', 'turn', 'back', 'pair', 'restart'][t]),
    };
    this.c = new WebAssembly.Instance(kit.module, { js }).exports;
    const put = d => { const p = this.c.alloc(d.length); new Uint8Array(this.c.memory.buffer, p, d.length).set(d); return p; };
    if (!this.c.init(put(kit.medium), put(kit.bold), seed)) throw new Error('no memory for the bar');
    this.scale = this.c.scale(), this.w = W * this.scale, this.h = H * this.scale;
    this.ms = 1000, this.dec = new TextDecoder(), this.enc = new TextEncoder();
  }
  words(...w) {                           // hands over words, each ended by a 0
    const b = this.enc.encode(w.join('\0') + '\0');
    new Uint8Array(this.c.memory.buffer, this.c.word(), 4096).set(b.subarray(0, 4095));
    return this;
  }
  set(prefs) {                            // {pet: 1, pages: "home,music", ...}
    let ok = true;
    for (const [k, v] of Object.entries(prefs)) ok = !!this.words(k, String(v === true ? 1 : v === false ? 0 : v)).c.set() && ok;
    this.c.prefs();
    return ok;
  }
  prefs() { const n = this.c.prefs_json(); return JSON.parse(this.dec.decode(new Uint8Array(this.c.memory.buffer, this.c.word(), n))); }
  demo(utc = Date.now() / 1000, tz = -new Date().getTimezoneOffset() * 60) { this.c.demo(utc, this.ms, tz); return this; }
  step(dt, utc = Date.now() / 1000) {
    if (this.down) this.touch(true, this.down.x, this.down.y); else if (this.hands) this.touch(false, 0, 0);
    this.ms += dt * 1000, this.c.step(utc, this.ms, dt);
    if (this.gone) this.down = null, this.gone = false;
    return this;
  }
  run(secs, utc, dt = 0.05) { for (let t = 0; t < secs; t += dt) this.step(dt, utc); return this; }   // a while goes by at once
  get page() { return PAGES[this.c.page()]; }
  go(page) { this.c.go(PAGES.indexOf(page)); return this; }
  show(page) { this.c.show(PAGES.indexOf(page)); return this; }
  touch(down, x, y) { this.c.touch(down ? 1 : 0, x, y); return this; }
  // A finger on a page of the browser: where it is, or null when it lifts. The bar gets to see
  // every tap, also one that's over before the next picture
  finger(at) { this.hands = true; if (at) this.down = at, this.gone = false; else if (this.down) this.gone = true; return this; }
  get held() { return !!this.down && !this.gone; }
  cancel() {                              // the browser took the finger to scroll the page: a drag to nowhere, not a tap
    const d = this.down;
    if (d) this.touch(true, d.x, d.y).touch(true, d.x + 15, d.y).touch(false, 0, 0), this.down = null, this.gone = false;
    return this;
  }
  pet(what) { return !!this.words(what).c.pet(); }
  banner(kind, title, body) { this.words(kind, title, body).c.banner(); return this; }
  claude(kind, { project = 'website', five = -1, week = -1, session = 1 } = {}) { this.words(project).c.claude(kind.charCodeAt(0), five, week, session); return this; }
  weather(icon, words, temp) { this.words(icon, words).c.weather(temp); return this; }
  pair(url, code) { this.words(url || '', code || '').c.pair(); return this; }
  bytes() { return new Uint8ClampedArray(this.c.memory.buffer, this.c.pixels(), this.w * this.h * 4); }
  draw(ctx) {                             // onto a canvas of this.w x this.h
    if (!this.image) this.image = new ImageData(this.w, this.h);
    this.image.data.set(this.bytes());
    ctx.putImageData(this.image, 0, 0);
    return this;
  }
  half() {                                // the picture at 640 x 172, for small previews. Always a new one: Safari looks at it later
    const a = this.bytes(), row = this.w * 4, o = new ImageData(W, H), d = o.data;
    if (this.scale === 1) return d.set(a), o;
    for (let y = 0, k = 0; y < H; y++)
      for (let x = 0, i = y * 2 * row; x < W; x++, i += 8, k += 4) {
        const j = i + row;
        d[k] = (a[i] + a[i + 4] + a[j] + a[j + 4]) >> 2, d[k + 1] = (a[i + 1] + a[i + 5] + a[j + 1] + a[j + 5]) >> 2, d[k + 2] = (a[i + 2] + a[i + 6] + a[j + 2] + a[j + 6]) >> 2, d[k + 3] = 255;
      }
    return o;
  }
  // A pet or Claude's creature on its own, see-through around it: 160 x 172 of the bar's pixels, its feet at y 158
  sprite({ critter = false, pet = 0, coat = 0, act = 2, t = 1, size = 1, left = false }) {
    const w = 160 * this.scale, h = H * this.scale, p = this.c.sprite(critter ? 1 : 0, pet, coat, act, t, size, left ? 1 : 0);
    return new ImageData(new Uint8ClampedArray(this.c.memory.buffer, p, w * h * 4).slice(), w, h);
  }
}
