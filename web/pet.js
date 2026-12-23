/* Pixel sprites for Deskbar: the pet, the Muse stand-in, weather icons.
   Everything is drawn from small character maps so the firmware can reuse
   the same maps (see docs/PROTOCOL.md). */
(function () {
  "use strict";

  // 16x16 maps. X = outline, O = body, o = light belly, W = wing/accent, H = horn.
  const MAPS = {
    cat: [
      "................",
      "..X.........X...",
      "..XX.......XX...",
      "..XOX.....XOX...",
      "..XOOXXXXXOOX...",
      "..XOOOOOOOOOOX..",
      ".XOOOOOOOOOOOOX.",
      ".XOOOOOOOOOOOOX.",
      ".XOOOOOOOOOOOOX.",
      ".XOOOooooooOOOX.",
      ".XOOooooooooOOX.",
      "..XOooooooooOX..",
      "..XOOooooooOOX..",
      "...XXOOOOOOXX...",
      ".....XXXXXX.....",
      "................",
    ],
    dog: [
      "................",
      "................",
      "....XXXXXXXX....",
      "..XXOOOOOOOOXX..",
      ".XOOXOOOOOOXOOX.",
      ".XOOXOOOOOOXOOX.",
      ".XOOXOOOOOOXOOX.",
      ".XOXOOOOOOOOXOX.",
      "..XXOOOOOOOOXX..",
      "...XOOooooOOX...",
      "...XOooooooOX...",
      "...XOooooooOX...",
      "...XOOooooOOX...",
      "....XXOOOOXX....",
      "......XXXX......",
      "................",
    ],
    dragon: [
      "................",
      "...H........H...",
      "...HH......HH...",
      "....XXXXXXXX....",
      "..XXOOOOOOOOXX..",
      ".XOOOOOOOOOOOOX.",
      "WXOOOOOOOOOOOOXW",
      "WXOOOOOOOOOOOOXW",
      "WWXOOooooooOOXWW",
      ".WXOooooooooOXW.",
      "..XOooooooooOX..",
      "..XOOooooooOOX..",
      "...XXOOOOOOXX...",
      "....X.XXXX.X....",
      "................",
      "................",
    ],
    blob: [
      "................",
      "................",
      "................",
      "......XXXX......",
      "....XXOOOOXX....",
      "...XOOOOOOOOX...",
      "..XOOOOOOOOOOX..",
      "..XOOOOOOOOOOX..",
      ".XOOOOOOOOOOOOX.",
      ".XOOOOooooOOOOX.",
      ".XOOOooooooOOOX.",
      ".XOOOooooooOOOX.",
      "..XOOOOOOOOOOX..",
      "...XXXXXXXXXX...",
      "................",
      "................",
    ],
  };
  // eye row and x positions (left eye, right eye), mouth row per kind
  const FACE = { cat: [8, 5, 10, 10], dog: [7, 6, 9, 10], dragon: [7, 5, 10, 10], blob: [8, 5, 10, 10] };
  const COLORS = {
    cat: { O: "#f0a35e", o: "#ffe0bd", X: "#3a2410" },
    dog: { O: "#c58b5a", o: "#f2dcc4", X: "#33200f" },
    dragon: { O: "#4fc489", o: "#c9f2d9", X: "#0f3a24", W: "#2f8f63", H: "#f3d27a" },
    blob: { O: "#9d8cf0", o: "#d9d1ff", X: "#2a2160" },
    other: { O: "#7fb3d5", o: "#d8ecf7", X: "#1c3a4f" },
  };

  function drawMap(ctx, map, colors, px, ox, oy) {
    for (let y = 0; y < map.length; y++) {
      for (let x = 0; x < map[y].length; x++) {
        const c = colors[map[y][x]];
        if (!c) continue;
        ctx.fillStyle = c;
        ctx.fillRect(ox + x * px, oy + y * px, px, px);
      }
    }
  }

  function px(ctx, x, y, s, color, ox, oy) {
    ctx.fillStyle = color;
    ctx.fillRect(ox + x * s, oy + y * s, s, s);
  }

  function heart(ctx, x, y, s, color) {
    const m = [".X.X.", "XXXXX", "XXXXX", ".XXX.", "..X.."];
    for (let r = 0; r < m.length; r++)
      for (let c = 0; c < 5; c++) if (m[r][c] === "X") { ctx.fillStyle = color; ctx.fillRect(x + c * s, y + r * s, s, s); }
  }

  /* mood: happy ok sad hungry tired sleep love eat play celebrate proud full yawn */
  function drawPet(ctx, kind, mood, t) {
    const W = ctx.canvas.width, H = ctx.canvas.height;
    ctx.clearRect(0, 0, W, H);
    const map = MAPS[kind] || MAPS.blob;
    const colors = COLORS[kind] || COLORS.other;
    const s = Math.floor(Math.min(W, H) / 18);
    const bounceSpeed = { play: 9, celebrate: 11, happy: 3, love: 4 }[mood] || 2;
    const amp = { play: 3, celebrate: 4, sleep: 0.5 }[mood] ?? 1;
    const bounce = Math.round(Math.abs(Math.sin(t / 1000 * bounceSpeed)) * amp) * -1 * (s / 2);
    const ox = Math.round((W - 16 * s) / 2);
    const oy = Math.round((H - 16 * s) / 2) + 8 + bounce;

    // shadow
    ctx.fillStyle = "rgba(255,255,255,0.06)";
    ctx.fillRect(ox + 3 * s, Math.round((H - 16 * s) / 2) + 8 + 15 * s, 10 * s, s);

    drawMap(ctx, map, colors, s, ox, oy);

    const [ey, lx, rx, my] = FACE[kind] || FACE.blob;
    const ink = colors.X;
    const blink = (t % 4200) < 140;
    const closed = mood === "sleep" || mood === "tired" || blink;
    if (mood === "happy" || mood === "celebrate" || mood === "love" || mood === "proud" || mood === "play") {
      // ^ ^ eyes
      for (const ex of [lx, rx]) { px(ctx, ex - 1, ey, s, ink, ox, oy); px(ctx, ex, ey - 1, s, ink, ox, oy); px(ctx, ex + 1, ey, s, ink, ox, oy); }
    } else if (closed) {
      for (const ex of [lx, rx]) { px(ctx, ex - 1, ey, s, ink, ox, oy); px(ctx, ex, ey, s, ink, ox, oy); px(ctx, ex + 1, ey, s, ink, ox, oy); }
    } else {
      for (const ex of [lx, rx]) { px(ctx, ex, ey - 1, s, ink, ox, oy); px(ctx, ex, ey, s, ink, ox, oy); px(ctx, ex - 1, ey, s, ink, ox, oy); px(ctx, ex - 1, ey - 1, s, ink, ox, oy); }
      px(ctx, lx, ey - 1, s, "#ffffff", ox, oy); px(ctx, rx, ey - 1, s, "#ffffff", ox, oy);
    }
    // mouth
    const mx = Math.round((lx + rx) / 2);
    if (mood === "sad" || mood === "hungry") {
      px(ctx, mx - 1, my + 1, s, ink, ox, oy); px(ctx, mx, my, s, ink, ox, oy); px(ctx, mx + 1, my + 1, s, ink, ox, oy);
    } else if (mood === "eat" || mood === "yawn" || mood === "celebrate") {
      const open = mood !== "eat" || Math.floor(t / 180) % 2 === 0;
      px(ctx, mx, my, s, ink, ox, oy); if (open) { px(ctx, mx, my + 1, s, "#c2445a", ox, oy); }
    } else if (mood !== "sleep") {
      px(ctx, mx - 1, my, s, ink, ox, oy); px(ctx, mx, my + 1, s, ink, ox, oy); px(ctx, mx + 1, my, s, ink, ox, oy);
    }
    // cheeks
    if (mood === "love" || mood === "happy" || mood === "proud") {
      px(ctx, lx - 2, ey + 1, s, "rgba(255,110,130,.55)", ox, oy); px(ctx, rx + 2, ey + 1, s, "rgba(255,110,130,.55)", ox, oy);
    }

    // extras floating above
    const ph = (t / 1000) % 2;
    if (mood === "sleep") {
      ctx.fillStyle = "#8d8dff"; ctx.font = `bold ${s * 3}px monospace`;
      ctx.fillText("z", ox + 13 * s, oy + 2 * s - ph * 6 * s / 2);
      ctx.font = `bold ${s * 2}px monospace`; ctx.fillText("z", ox + 15 * s, oy - ph * 4);
    } else if (mood === "love") {
      heart(ctx, ox + 12 * s, oy - ph * 3 * s, Math.max(2, s / 2), "#ff6b8a");
      heart(ctx, ox + 1 * s, oy + s - ((ph + 1) % 2) * 3 * s, Math.max(2, s / 2), "#ff6b8a");
    } else if (mood === "hungry") {
      ctx.fillStyle = "#f3d27a"; ctx.font = `bold ${s * 3}px monospace`; ctx.fillText("?", ox + 14 * s, oy + 2 * s);
    } else if (mood === "tired") {
      px(ctx, 14, 3, s, "#5aa9ff", ox, oy); px(ctx, 14, 4, s, "#5aa9ff", ox, oy);
    } else if (mood === "celebrate" || mood === "proud") {
      const cols = ["#ffd35a", "#ff6b5e", "#5aa9ff", "#4fd18b", "#a68cff"];
      for (let i = 0; i < 10; i++) {
        const a = (t / 600 + i * 0.63) % 1;
        ctx.fillStyle = cols[i % cols.length];
        ctx.fillRect(ox + ((i * 37) % 16) * s, oy - 2 * s + a * 18 * s, s / 1.5, s / 1.5);
      }
    } else if (mood === "eat") {
      ctx.fillStyle = "#8a5a2b"; ctx.fillRect(ox + 4 * s, oy + 16 * s - 4, 8 * s, 2 * s);
      ctx.fillStyle = "#e8b04a"; ctx.fillRect(ox + 5 * s, oy + 15 * s - 4, 6 * s, s);
    }
  }

  // Muse stand-in: a friendly round pixel face that bobs and "talks".
  function drawMuse(ctx, t, talking) {
    const W = ctx.canvas.width;
    ctx.clearRect(0, 0, W, W);
    const s = 8;
    const bob = Math.round(Math.sin(t / 700) * 1.5);
    const face = [
      "....XXXXXXXX....",
      "..XXOOOOOOOOXX..",
      ".XOOOOOOOOOOOOX.",
      ".XOOOOOOOOOOOOX.",
      "XOOOOOOOOOOOOOOX",
      "XOOOOOOOOOOOOOOX",
      "XOOOOOOOOOOOOOOX",
      "XOOOOOOOOOOOOOOX",
      "XOOOOOOOOOOOOOOX",
      "XOOOOOOOOOOOOOOX",
      "XOOOOOOOOOOOOOOX",
      ".XOOOOOOOOOOOOX.",
      ".XOOOOOOOOOOOOX.",
      "..XXOOOOOOOOXX..",
      "....XXXXXXXX....",
      "................",
    ];
    drawMap(ctx, face, { X: "#5b6cff", O: "#20263f" }, s, 0, bob * s / 2);
    const blink = (t % 3800) < 130;
    ctx.fillStyle = "#9fd0ff";
    for (const ex of [4, 10]) ctx.fillRect(ex * s, (blink ? 7 : 5) * s + bob * s / 2, 2 * s, blink ? s / 2 : 3 * s);
    const open = talking ? (Math.floor(t / 120) % 3) : 0;
    ctx.fillRect(6 * s, 10 * s + bob * s / 2, 4 * s, s + open * s / 2);
  }

  // Weather icons, flat and chunky so they read at 56px.
  function drawWeather(ctx, icon, isDay) {
    // drawn on a 56-unit grid, scaled to the canvas (56 px on Home, smaller for the forecast)
    const size = ctx.canvas.width;
    ctx.setTransform(1, 0, 0, 1, 0, 0);
    ctx.clearRect(0, 0, size, size);
    ctx.setTransform(size / 56, 0, 0, size / 56, 0, 0);
    const W = 56;
    const sun = (x, y, r) => {
      ctx.fillStyle = "#ffcc4d"; ctx.beginPath(); ctx.arc(x, y, r, 0, 7); ctx.fill();
    };
    const moon = (x, y, r) => {
      ctx.fillStyle = "#d9d6ff"; ctx.beginPath(); ctx.arc(x, y, r, 0, 7); ctx.fill();
      ctx.fillStyle = "#050506"; ctx.beginPath(); ctx.arc(x + r * 0.45, y - r * 0.3, r * 0.85, 0, 7); ctx.fill();
    };
    const cloud = (x, y, k, color) => {
      ctx.fillStyle = color || "#c7cbd6";
      ctx.beginPath();
      ctx.arc(x - 10 * k, y + 2 * k, 8 * k, 0, 7);
      ctx.arc(x, y - 4 * k, 11 * k, 0, 7);
      ctx.arc(x + 11 * k, y + 2 * k, 8 * k, 0, 7);
      ctx.fill();
      ctx.fillRect(x - 10 * k, y + 2 * k, 21 * k, 8 * k);
    };
    const drops = (color, n) => {
      ctx.fillStyle = color;
      for (let i = 0; i < n; i++) ctx.fillRect(16 + i * 9, 42 + (i % 2) * 4, 3, 8);
    };
    const c = W / 2;
    switch (icon) {
      case "clear": isDay ? sun(c, c, 15) : moon(c, c, 15); break;
      case "partly": isDay ? sun(c + 9, c - 9, 11) : moon(c + 9, c - 9, 10); cloud(c - 2, c + 6, 0.9); break;
      case "fog": cloud(c, c - 4, 0.9, "#9ea3ad"); ctx.fillStyle = "#9ea3ad"; ctx.fillRect(10, 42, 36, 3); ctx.fillRect(14, 48, 30, 3); break;
      case "drizzle": cloud(c, c - 6, 0.9); drops("#7cb7ff", 3); break;
      case "rain": cloud(c, c - 6, 0.9, "#aab0bd"); drops("#5aa9ff", 4); break;
      case "showers": isDay ? sun(c + 10, c - 12, 9) : moon(c + 10, c - 12, 8); cloud(c - 2, c - 4, 0.85); drops("#5aa9ff", 3); break;
      case "snow": cloud(c, c - 6, 0.9); ctx.fillStyle = "#ffffff"; for (let i = 0; i < 4; i++) ctx.fillRect(15 + i * 8, 43 + (i % 2) * 5, 4, 4); break;
      case "storm": cloud(c, c - 6, 0.9, "#8c92a0"); ctx.fillStyle = "#ffd35a"; ctx.beginPath(); ctx.moveTo(30, 36); ctx.lineTo(22, 48); ctx.lineTo(28, 48); ctx.lineTo(24, 56); ctx.lineTo(36, 44); ctx.lineTo(30, 44); ctx.closePath(); ctx.fill(); break;
      default: cloud(c, c, 1); break;
    }
  }

  window.Sprites = { drawPet, drawMuse, drawWeather, MAPS, FACE, COLORS };
})();
