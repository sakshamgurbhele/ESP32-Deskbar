// Packs the control centre into the files the bar carries (main/www/) and, on request,
// everything of the bar's that the website shows: its screens, letters and icon, and the
// control centre with a pretend bar:
//   node web/build.mjs [website/folder]
// Needs nothing but node. After a change to the drawing code run  sh web/wasm.sh  first
// (for the website also  sh web/wasm.sh 3 ).
import { createHash } from 'node:crypto';
import { copyFileSync, existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { deflateSync, gunzipSync, gzipSync } from 'node:zlib';
import * as T from './twin.js';

const here = dirname(fileURLToPath(import.meta.url)), www = join(here, '../main/www'), fonts = join(here, '../main/fonts');
mkdirSync(join(here, 'out'), { recursive: true });
if (!existsSync(join(here, 'out/sim.wasm'))) writeFileSync(join(here, 'out/sim.wasm'), gunzipSync(readFileSync(join(www, 'sim.wasm.gz'))));   // a fresh clone: the one the bar carries
const read = f => readFileSync(join(here, f), 'utf8');
const hash = (d, how = 'base64') => createHash('sha256').update(d).digest(how);
const gz = d => { const z = gzipSync(d, { level: 9 }); z[9] = 255; return z; };   // the same bytes on every computer
const kb = n => (n / 1024).toFixed(1) + ' KB';

export function png(rgba, w, h) {           // 8-bit colour with see-through
  const crcs = Array.from({ length: 256 }, (_, n) => { for (let k = 0; k < 8; k++) n = n & 1 ? 0xedb88320 ^ (n >>> 1) : n >>> 1; return n >>> 0; });
  const chunk = (type, data) => {
    const b = Buffer.alloc(12 + data.length);
    b.writeUInt32BE(data.length), b.write(type, 4, 'latin1'), Buffer.from(data).copy(b, 8);
    let c = 0xffffffff;
    for (let i = 4; i < 8 + data.length; i++) c = crcs[(c ^ b[i]) & 255] ^ (c >>> 8);
    return b.writeUInt32BE((c ^ 0xffffffff) >>> 0, 8 + data.length), b;
  };
  const head = Buffer.alloc(13), rows = Buffer.alloc(h * (1 + w * 4));
  head.writeUInt32BE(w), head.writeUInt32BE(h, 4), head.set([8, 6, 0, 0, 0], 8);
  for (let y = 0; y < h; y++) Buffer.from(rgba.buffer, rgba.byteOffset + y * w * 4, w * 4).copy(rows, y * (1 + w * 4) + 1);
  return Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', head), chunk('IDAT', deflateSync(rows, { level: 9 })), chunk('IEND', Buffer.alloc(0))]);
}

// The cat on its hill, in the colours of the Home page
export function icon(twin, size) {
  const cat = twin.sprite({ act: T.ACT.sit, t: 1.3, size: 1.12 }), out = new Uint8ClampedArray(size * size * 4), N = 4;
  const mix = (a, b, k) => a.map((v, i) => v + (b[i] - v) * Math.min(1, Math.max(0, k)));
  const at = (x, y) => {                    // 0..1 both ways
    let c = mix([76, 145, 214], [176, 217, 240], y / 0.75);
    if (Math.hypot(x - 0.24, y - 0.25) < 0.095) c = [255, 231, 168];
    if (y > 0.63 + 0.05 * Math.sin(x * 5 + 2)) c = [95, 157, 143];
    if (y > 0.74 + 0.045 * Math.sin(x * 4.2 + 0.3)) c = [58, 120, 97];
    const u = 320 / 0.98, px = Math.floor(160 + (x - 0.52) * u), py = Math.floor(316 + (y - 0.9) * u);   // the cat's feet at 0.9
    if (px >= 0 && py >= 0 && px < cat.width && py < cat.height) { const i = (py * cat.width + px) * 4, a = cat.data[i + 3] / 255; c = mix(c, [cat.data[i], cat.data[i + 1], cat.data[i + 2]], a); }
    return c;
  };
  for (let y = 0; y < size; y++)
    for (let x = 0; x < size; x++) {
      const s = [0, 0, 0];
      for (let j = 0; j < N * N; j++) at((x + (j % N + 0.5) / N) / size, (y + (Math.floor(j / N) + 0.5) / N) / size).forEach((v, k) => (s[k] += v));
      out.set([...s.map(v => v / N / N), 255], (y * size + x) * 4);
    }
  return png(out, size, size);
}

export async function bar(seed = 5) {        // the bar itself, for node
  globalThis.ImageData ||= class { constructor(d, w, h) { if (typeof d === 'number') (this.width = d), (this.height = w), (this.data = new Uint8ClampedArray(d * w * 4)); else (this.data = d), (this.width = w), (this.height = h); } };
  const kit = await T.load({ wasm: new Uint8Array(readFileSync(join(here, 'out/sim.wasm'))), medium: new Uint8Array(readFileSync(join(fonts, 'Montserrat-Medium.ttf'))), bold: new Uint8Array(readFileSync(join(fonts, 'Montserrat-Bold.ttf'))) });
  return new T.Twin(kit, { seed });
}

function page({ root, sim, demo, connect }) {
  const css = read('app.css').replace(/url\(\/(\w+)\.ttf\)/g, `url(${root}$1.ttf)`).replace(/\/\*[^]*?\*\//g, '').replace(/\n\s+/g, '\n').trim();
  const twin = `const { load, Twin, PAGES, PETS, W, H } = (() => {\n${read('twin.js').replace(/^export /gm, '')}\nreturn { load, Twin, PAGES, PETS, W, H };\n})();`;
  const app = read('app.js').replace(/^import .* from '\.\/twin\.js';$/m, '');
  // Opened from the disk a page may not fetch anything: then the files come as a script.
  const local = demo && `if (location.protocol === 'file:') {
    await new Promise((ok, no) => document.head.append(Object.assign(document.createElement('script'), { src: '${root}js/local.js', onload: ok, onerror: no })));
    window.DESKBAR_DEMO.files = Object.fromEntries(Object.entries(window.DESKBAR_FILES).map(([k, v]) => [k, Uint8Array.from(atob(v), c => c.charCodeAt(0))]));
  }`;
  const js = `${demo ? `window.DESKBAR_DEMO = ${JSON.stringify(demo)};\n${local}` : `window.SIM = ${JSON.stringify(sim)};`}\n${twin}\n${app}`.replace(/^\s*\/\/.*\n/gm, '').replace(/^\s+/gm, '');
  if (js.includes('</script') || css.includes('</style')) throw new Error('would end too early');
  const csp = `default-src 'none'; script-src 'sha256-${hash(js)}'${demo ? " 'self'" : ''} 'wasm-unsafe-eval'; style-src 'sha256-${hash(css)}'; img-src 'self' data: blob:; font-src 'self'; connect-src ${connect}; base-uri 'none'; form-action 'none'`;
  const parts = { csp, root, css, js };
  return read('index.html').replace(/\{\{(\w+)\}\}/g, (_, k) => parts[k]);
}

if (process.argv[1] === fileURLToPath(import.meta.url)) {
  const wasm = readFileSync(join(here, 'out/sim.wasm')), version = hash(wasm, 'hex').slice(0, 10), site = process.argv[2];
  mkdirSync(www, { recursive: true });
  const html = page({ root: '/', sim: `/sim.wasm?v=${version}`, connect: "'self' http://deskbar.local" }), one = gz(html), two = gz(wasm);
  writeFileSync(join(here, 'out/index.html'), html);
  writeFileSync(join(www, 'index.html.gz'), one), writeFileSync(join(www, 'sim.wasm.gz'), two);
  const pic = icon(await bar(), 180);
  writeFileSync(join(www, 'icon.png'), pic);
  console.log(`main/www: page ${kb(html.length)} (${kb(one.length)} packed), bar ${kb(wasm.length)} (${kb(two.length)} packed), icon ${kb(pic.length)}`);
  if (site) {
    const to = f => join(site, 'assets', f), put = (f, d) => (writeFileSync(to(f), d), `${f} ${kb(d.length)}`);
    for (const d of ['js', '../demo']) mkdirSync(to(d), { recursive: true });
    const medium = readFileSync(join(fonts, 'Montserrat-Medium.ttf')), bold = readFileSync(join(fonts, 'Montserrat-Bold.ttf')), b64 = d => Buffer.from(d).toString('base64');
    copyFileSync(join(fonts, 'OFL.txt'), to('OFL.txt'));
    const names = 'load, Twin, PAGES, PETS, ACT, CRITTER, MUSIC, W, H';
    const made = [
      put('sim.wasm', wasm), put('sim3.wasm', readFileSync(join(here, 'out/sim3.wasm'))), put('medium.ttf', medium), put('bold.ttf', bold), put('icon.png', pic),
      put('js/twin.js', `// Made by deskbar/firmware/web/build.mjs from twin.js there: don't change it here.\nwindow.DESKBAR = (() => {\n${read('twin.js').replace(/^export /gm, '')}\nreturn { ${names} };\n})();\n`),
      put('js/local.js', `// Made by deskbar/firmware/web/build.mjs. Only read when the page is opened straight from the disk.\nwindow.DESKBAR_FILES = ${JSON.stringify({ wasm: b64(wasm), medium: b64(medium), bold: b64(bold) })};\n`),
    ];
    const root = '../assets/';
    writeFileSync(join(site, 'demo/index.html'), page({ root, demo: { home: '../', files: { wasm: `${root}sim.wasm?v=${version}`, medium: `${root}medium.ttf`, bold: `${root}bold.ttf` } }, connect: "'self'" }));
    console.log(`website: ${made.join(', ')}, demo/index.html`);
  }
}
