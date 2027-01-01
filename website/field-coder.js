/* Field Coder v7 — Flagship AI Chat UI (ChatGPT / Claude / Gemini pattern)
 * Collapsible sidebar + chat history + model switcher + live WebGL shader & SVG .inf previews.
 * Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
 */
(function () {
  "use strict";

  const root = document.getElementById("fc-app");
  if (!root) return;

  function fcTrack(name, params) {
    try {
      const payload = params || {};
      if (typeof window.gtag === "function") {
        window.gtag("event", name, payload);
      } else {
        window.dataLayer = window.dataLayer || [];
        window.dataLayer.push({ event: name, ...payload });
      }
    } catch {}
  }

  const isLocalPreview =
    location.hostname === "127.0.0.1" || location.hostname === "localhost";
  const API_BASE = (
    root.dataset.api ||
    (isLocalPreview
      ? "https://infinitedevices.org/api/field-coder"
      : "/api/field-coder")
  ).replace(/\/+$/, "");

  const MODES = {
    unified: { ext: ".field", dot: "var(--ink-2)" },
    ask:     { ext: "docs", dot: "var(--ink-2)" },
    visual:  { ext: ".field", dot: "var(--ink-2)" },
    sound:   { ext: ".synth.field", dot: "var(--ink-2)" },
    "3d":    { ext: ".primitive.field", dot: "var(--ink-2)" },
    graph:   { ext: ".inf", dot: "var(--ink-2)" },
    fix:     { ext: ".field", dot: "var(--ink-2)" },
    iterate: { ext: ".field", dot: "var(--ink-2)" },
  };

  const TILES = [
    {
      label: "Shortcuts",
      domain: "ask",
      icon: `<svg viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><rect x="2.5" y="4.5" width="15" height="11" rx="2.5"/><path d="M5.5 8h1.5M9.2 8h1.5M13 8h1.5M6.5 11.8h7"/></svg>`,
      prompt: "List the essential keyboard shortcuts for Infinite (canvas, 2D View, 3D View, Timeline, Mixer, Drums).",
    },
    {
      label: "Explain site",
      domain: "ask",
      icon: `<svg viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><rect x="3.5" y="3" width="13" height="14" rx="2.2"/><path d="M6.8 7h6.4M6.8 10h6.4M6.8 13h4"/></svg>`,
      prompt: "Summarize Infinite and explain what is on every main page of infinitedevices.org.",
    },
    {
      label: "Plasma",
      domain: "visual",
      icon: `<svg viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.5"><circle cx="10" cy="10" r="6.8"/><circle cx="10" cy="10" r="3.4"/><circle cx="10" cy="10" r="1" fill="currentColor" stroke="none"/></svg>`,
      prompt: "Write a Field Pixel shader with aspect-corrected concentric plasma rings.",
    },
    {
      label: "FM Synth",
      domain: "sound",
      icon: `<svg viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><path d="M2.5 10h2.5l2-5.5 3 11 2.4-7 1.8 1.5h3.3"/></svg>`,
      prompt: "Create a Field Synth bass with a 2:1 FM modulator, one-pole lowpass filter, and tanh() saturation.",
    },
    {
      label: "3D Torus",
      domain: "3d",
      icon: `<svg viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linejoin="round"><path d="M10 3.2 16.2 6.7V13.4L10 16.9 3.8 13.4V6.7Z"/><path d="M10 10.05V3.2M10 10.05 16.2 13.4M10 10.05 3.8 13.4"/></svg>`,
      prompt: "Write a 3D Field Primitive generating a breathing twisted torus with normal and vertex color.",
    },
    {
      label: ".inf Patch",
      domain: "graph",
      icon: `<svg viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><rect x="2.8" y="4" width="5.2" height="4.8" rx="1.4"/><rect x="12" y="11.2" width="5.2" height="4.8" rx="1.4"/><path d="M8 6.4c3.2 0 1 7.2 4 7.2"/></svg>`,
      prompt: "Generate a complete .inf patch with a Field Pixel shader routed through Bloom into Output.",
    },
  ];

  const ICONS = {
    copy: `<svg viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><rect x="7" y="7" width="9" height="9" rx="2"/><path d="M13 7V5a2 2 0 0 0-2-2H5a2 2 0 0 0-2 2v6a2 2 0 0 0 2 2h2"/></svg>`,
    check: `<svg viewBox="0 0 20 20" fill="none" stroke="var(--cat-source)" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round"><path d="M4.5 10.5 8.2 14.2 15.5 6.5"/></svg>`,
    download: `<svg viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M10 3.5v9M6.5 9.2 10 12.7l3.5-3.5M4 15.8h12"/></svg>`,
    iterate: `<svg viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M3.8 14.8 6.5 14l8.3-8.3a1.5 1.5 0 0 0-2.1-2.1L4.4 11.9l-.6 2.9Z"/></svg>`,
    send: `<path d="M10 15.5V4.5M5.5 9 10 4.5 14.5 9"/>`,
    stop: `<rect x="6" y="6" width="8" height="8" rx="1.5" fill="currentColor" stroke="none"/>`,
    avatar: `<svg viewBox="0 0 32 16" fill="none"><path d="M8.5 3.5C5.4 3.5 3 5.5 3 8s2.4 4.5 5.5 4.5c4.1 0 6.8-9 11-9 3.1 0 5.5 2 5.5 4.5s-2.4 4.5-5.5 4.5c-4.1 0-6.8-9-11-9Z" stroke="var(--signal)" stroke-width="2.4" stroke-linecap="round"/></svg>`,
  };

  const STORAGE_KEY = "fc_web_chats_v1";

  function loadChats() {
    try { return JSON.parse(localStorage.getItem(STORAGE_KEY) || "[]") || []; }
    catch { return []; }
  }
  function saveChats(chats) {
    try { localStorage.setItem(STORAGE_KEY, JSON.stringify(chats.slice(0, 20))); } catch {}
  }

  const state = {
    engine: "cloud",
    domain: "unified",
    localUrl: localStorage.getItem("fc_local_url") || "http://127.0.0.1:8099/v1",
    cloudConfigured: false,
    remaining: null,
    dailyLimit: 10,
    busy: false,
    abortCtrl: null,
    chats: loadChats(),
    activeChatId: null,
  };

  const scrollEl = document.getElementById("fc-scroll");
  const messagesEl = document.getElementById("fc-messages");
  const emptyEl = document.getElementById("fc-empty");
  const tilesEl = document.getElementById("fc-tiles");
  const historyEl = document.getElementById("fc-history");
  const inputEl = document.getElementById("fc-input");
  const sendBtn = document.getElementById("fc-send");
  const sendIc = document.getElementById("fc-send-ic");
  const clearBtn = document.getElementById("fc-clear");
  const newChatBtn = document.getElementById("fc-new-chat");
  const sideOpenBtn = document.getElementById("fc-side-open");
  const sideCloseBtn = document.getElementById("fc-side-close");
  const modelBtn = document.getElementById("fc-model-btn");
  const modelMenu = document.getElementById("fc-model-menu");
  const localInline = document.getElementById("fc-local-inline");
  const localInput = document.getElementById("fc-local-url");
  const localTestBtn = document.getElementById("fc-local-test");
  const localDot = document.getElementById("fc-local-dot");
  const scrim = document.getElementById("fc-scrim");

  const activeRafs = [];

  function initOrbCanvas() {
    const c = document.getElementById("fc-orb-canvas");
    if (!c) return;
    const ctx = c.getContext("2d");
    if (!ctx) return;
    c.width = 160; c.height = 160;
    const t0 = performance.now();
    const tick = (now) => {
      if (!document.body.contains(c)) return;
      if (!emptyEl.hidden) {
        const t = (now - t0) * 0.001;
        ctx.clearRect(0, 0, 160, 160);
        const x1 = 80 + Math.cos(t * 0.9) * 32, y1 = 80 + Math.sin(t * 1.1) * 26;
        const g1 = ctx.createRadialGradient(x1, y1, 4, x1, y1, 74);
        g1.addColorStop(0, "rgba(255, 107, 53, 0.34)");
        g1.addColorStop(1, "rgba(255, 107, 53, 0)");
        ctx.fillStyle = g1; ctx.fillRect(0, 0, 160, 160);
        const x2 = 80 - Math.cos(t * 0.7) * 34, y2 = 80 - Math.sin(t * 0.85) * 28;
        const g2 = ctx.createRadialGradient(x2, y2, 4, x2, y2, 78);
        g2.addColorStop(0, "rgba(167, 177, 255, 0.36)");
        g2.addColorStop(1, "rgba(167, 177, 255, 0)");
        ctx.fillStyle = g2; ctx.fillRect(0, 0, 160, 160);
      }
      requestAnimationFrame(tick);
    };
    requestAnimationFrame(tick);
  }

  function escHtml(s) {
    return String(s).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;");
  }

  function renderProse(raw) {
    const src = String(raw || "").replace(/<think>[\s\S]*?<\/think>\s*/gi, "").trim();
    const parts = src.split(/(```[a-zA-Z0-9._-]*\n[\s\S]*?```)/g);
    return parts.map((seg) => {
      const fm = seg.match(/^```[a-zA-Z0-9._-]*\n([\s\S]*?)```$/);
      if (fm) return `<div class="fc-prose-code"><pre>${escHtml(fm[1].replace(/\n$/, ""))}</pre></div>`;
      const lines = seg.trim().split("\n");
      const out = [];
      let inList = false;
      const inline = (l) => {
        let s = escHtml(l);
        s = s.replace(/\*\*(.+?)\*\*/g, "<strong>$1</strong>");
        s = s.replace(/`([^`]+)`/g, "<code>$1</code>");
        s = s.replace(/\[([^\]]+)\]\((https?:\/\/[^\s)]+|\/[^\s)]+)\)/g, (_, lab, href) => {
          const safe = /^https?:\/\//.test(href) ? href : "https://infinitedevices.org" + href;
          return `<a href="${safe}" target="_blank" rel="noopener">${lab}</a>`;
        });
        return s;
      };
      for (const rawLine of lines) {
        const l = rawLine.trim();
        if (!l) { if (inList) { out.push("</ul>"); inList = false; } continue; }
        if (/^[-*]\s+/.test(l) || /^\d+\.\s+/.test(l)) {
          if (!inList) { out.push("<ul>"); inList = true; }
          out.push(`<li>${inline(l.replace(/^([-*]|\d+\.)\s+/, ""))}</li>`);
        } else {
          if (inList) { out.push("</ul>"); inList = false; }
          out.push(`<p>${inline(l)}</p>`);
        }
      }
      if (inList) out.push("</ul>");
      return out.join("");
    }).join("");
  }

  function stripThinkingAndFences(raw) {
    if (!raw) return "";
    let s = String(raw).replace(/<think>[\s\S]*?<\/think>\s*/gi, "");
    const openIdx = s.indexOf("<think>");
    if (openIdx !== -1 && s.indexOf("</think>", openIdx) === -1) s = s.slice(0, openIdx);
    s = s.trim();
    const fence = s.match(/^```[a-zA-Z0-9._-]*\n([\s\S]*?)\n```$/);
    if (fence) s = fence[1];
    return s;
  }

  function guessExt(domain, code) {
    if (/^\s*infinite-patch\s+1\b/m.test(code)) return ".inf";
    if (/\bfunction\s+draw\s*\(/m.test(code)) {
      return /\b(box|sphere|torus|cylinder|rotateX|rotateY)\s*\(/.test(code) ? ".sketch3d.js" : ".sketch.js";
    }
    if (/\bP\s*=|\bP\.[xyz]\s*[+\-*\/]?=/.test(code)) return domain === "3d" ? ".primitive.field" : ".modifier.field";
    if (/\bout\s*=/.test(code) && /\b(sr|freq|gate|delay\(|state\s+float)\b/.test(code)) {
      return /\bin\b/.test(code) ? ".effect.field" : ".synth.field";
    }
    if (/\btick\s*\(|\bnote\s*\(/.test(code)) return ".notes.field";
    return (MODES[domain] && MODES[domain].ext) || ".field";
  }

  function tryCompileFieldPixelPreview(code, canvas) {
    if (!/\bcol\s*=/.test(code) || /\b(sr|freq|gate|P\s*=|infinite-patch|function\s+draw)\b/.test(code)) return false;
    const gl = canvas.getContext("webgl2") || canvas.getContext("webgl");
    if (!gl) return false;
    const declared = new Set(["uv", "xy", "col", "res", "aspect", "alpha", "age", "t", "dt", "frame", "pi", "tau"]);
    const body = [];
    for (let rawLine of code.split("\n")) {
      const line = rawLine.replace(/\/\/.*$/, "").trim();
      if (!line) continue;
      const pm = line.match(/^param\s+(float|vec2|vec3)\s+([A-Za-z_]\w*)\s*=\s*([^[\n;]+)/);
      if (pm) { declared.add(pm[2]); body.push(`  ${pm[1]} ${pm[2]} = ${pm[3].trim()};`); continue; }
      if (/^(state|attrib)\s+/.test(line)) return false;
      const am = line.match(/^([A-Za-z_]\w*)\s*=\s*(.+)$/);
      if (am && !declared.has(am[1])) {
        const rhs = am[2].replace(/;$/, "");
        let typ = "float";
        if (/\bvec3\s*\(/.test(rhs) || /\bmix\s*\(\s*c_/.test(rhs)) typ = "vec3";
        else if (/\bvec2\s*\(/.test(rhs)) typ = "vec2";
        declared.add(am[1]);
        body.push(`  ${typ} ${am[1]} = ${rhs};`);
        continue;
      }
      body.push("  " + (line.endsWith(";") ? line : line + ";"));
    }
    const vsSrc = `attribute vec2 aPos; varying vec2 vUv; void main(){ vUv=aPos*0.5+0.5; gl_Position=vec4(aPos,0.0,1.0); }`;
    const fsSrc = `
      precision highp float; varying vec2 vUv;
      uniform float t; uniform vec2 res; uniform float aspect;
      float atan2(float y, float x){ return atan(y,x); }
      float lerp(float a, float b, float k){ return mix(a,b,k); }
      vec2 lerp(vec2 a, vec2 b, float k){ return mix(a,b,k); }
      vec3 lerp(vec3 a, vec3 b, float k){ return mix(a,b,k); }
      float rand(vec2 p){ return fract(sin(dot(p, vec2(12.9898,78.233)))*43758.5453); }
      float noise(vec2 p){
        vec2 i=floor(p), f=fract(p); f=f*f*(3.0-2.0*f);
        return mix(mix(rand(i),rand(i+vec2(1,0)),f.x), mix(rand(i+vec2(0,1)),rand(i+vec2(1,1)),f.x), f.y);
      }
      void main(){
        vec2 uv=vUv; vec2 xy=uv*res; vec3 col=vec3(0.0); float alpha=1.0; float dt=0.016; float frame=floor(t*60.0);
        ${body.join("\n")}
        gl_FragColor=vec4(clamp(col,0.0,1.0), clamp(alpha,0.0,1.0));
      }`;
    const compile = (type, src) => {
      const sh = gl.createShader(type); gl.shaderSource(sh, src); gl.compileShader(sh);
      if (!gl.getShaderParameter(sh, gl.COMPILE_STATUS)) { gl.deleteShader(sh); return null; }
      return sh;
    };
    const vs = compile(gl.VERTEX_SHADER, vsSrc), fs = compile(gl.FRAGMENT_SHADER, fsSrc);
    if (!vs || !fs) return false;
    const prog = gl.createProgram();
    gl.attachShader(prog, vs); gl.attachShader(prog, fs); gl.linkProgram(prog);
    if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) return false;
    const buf = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, buf);
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1,-1, 1,-1, -1,1, 1,1]), gl.STATIC_DRAW);
    const locPos = gl.getAttribLocation(prog, "aPos"), locT = gl.getUniformLocation(prog, "t");
    const locRes = gl.getUniformLocation(prog, "res"), locAspect = gl.getUniformLocation(prog, "aspect");
    let rafId = 0; const t0 = performance.now();
    const render = (now) => {
      if (!document.body.contains(canvas)) { cancelAnimationFrame(rafId); return; }
      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      const w = Math.max(2, Math.floor(canvas.clientWidth * dpr)), h = Math.max(2, Math.floor(canvas.clientHeight * dpr));
      if (canvas.width !== w || canvas.height !== h) { canvas.width = w; canvas.height = h; }
      gl.viewport(0, 0, w, h); gl.useProgram(prog); gl.bindBuffer(gl.ARRAY_BUFFER, buf);
      gl.enableVertexAttribArray(locPos); gl.vertexAttribPointer(locPos, 2, gl.FLOAT, false, 0, 0);
      gl.uniform1f(locT, (now - t0) * 0.001); gl.uniform2f(locRes, w, h); gl.uniform1f(locAspect, w / Math.max(1, h));
      gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
      rafId = requestAnimationFrame(render);
    };
    rafId = requestAnimationFrame(render);
    activeRafs.push(() => cancelAnimationFrame(rafId));
    return true;
  }

  function tryRenderInfGraph(code, container) {
    if (!/^\s*infinite-patch\s+1\b/m.test(code)) return false;
    const nodes = [], byId = new Map();
    let cur = null;
    for (const raw of code.split("\n")) {
      const line = raw.trim();
      const nm = line.match(/^node\s+\d+\s+(\S+)\s+(.+)$/);
      if (nm) { cur = { cat: nm[1], type: nm[2].trim(), id: `n${nodes.length}` }; nodes.push(cur); continue; }
      if (cur && line.startsWith("id ")) { cur.id = line.slice(3).trim(); byId.set(cur.id, cur); }
      if (line === "end") cur = null;
    }
    if (!nodes.length) return false;
    nodes.forEach((n) => { if (!byId.has(n.id)) byId.set(n.id, n); });
    const wires = [];
    for (const raw of code.split("\n")) {
      const wm = raw.trim().match(/^(cable|aud|note|geo)\s+(\S+)\s+\S+\s+(\S+)/);
      if (wm && byId.has(wm[2]) && byId.has(wm[3])) wires.push({ dst: wm[2], src: wm[3] });
    }
    const W = 680, H = 136, step = W / (nodes.length + 1), pos = new Map();
    nodes.forEach((n, i) => pos.set(n.id, { x: step * (i + 1), y: H / 2 }));
    const catColor = (c) => {
      const k = c.toLowerCase();
      if (k.includes("source")) return "var(--cat-source)";
      if (k.includes("synth")) return "var(--cat-synths)";
      if (k.includes("audio")) return "var(--cat-audioeffects)";
      if (k.includes("3d")) return "var(--cat-3d)";
      if (k.includes("effect")) return "var(--cat-effects)";
      if (k.includes("utility")) return "var(--accent)";
      return "var(--signal)";
    };
    const paths = wires.map((w) => {
      const a = pos.get(w.src), b = pos.get(w.dst);
      const dx = Math.max(36, Math.abs(b.x - a.x) * 0.45);
      return `<path d="M ${a.x + 54} ${a.y} C ${a.x + 54 + dx} ${a.y}, ${b.x - 54 - dx} ${b.y}, ${b.x - 54} ${b.y}" fill="none" stroke="var(--signal)" stroke-width="2" stroke-opacity="0.8"/>`;
    }).join("");
    const boxes = nodes.map((n) => {
      const p = pos.get(n.id), col = catColor(n.cat);
      const label = n.type.length > 12 ? n.type.slice(0, 11) + "…" : n.type;
      return `<g transform="translate(${p.x - 54}, ${p.y - 22})"><rect width="108" height="44" rx="14" fill="var(--surface-1)"/><circle cx="15" cy="22" r="4.5" fill="${col}"/><text x="27" y="26" fill="var(--ink)" font-family="Geist, system-ui, sans-serif" font-size="11.5" font-weight="600">${label}</text></g>`;
    }).join("");
    container.innerHTML = `<svg class="fc-graph-svg" viewBox="0 0 ${W} ${H}" role="img" aria-label="Patch graph">${paths}${boxes}</svg>`;
    return true;
  }

  function getActiveChat() {
    return state.chats.find((c) => c.id === state.activeChatId) || null;
  }

  function ensureActiveChat(firstPrompt, domain) {
    let chat = getActiveChat();
    if (!chat) {
      chat = {
        id: "c_" + Date.now().toString(36),
        title: firstPrompt.replace(/\s+/g, " ").slice(0, 28),
        domain,
        messages: [],
      };
      state.chats.unshift(chat);
      state.activeChatId = chat.id;
      saveChats(state.chats);
      renderHistory();
    }
    return chat;
  }

  function renderHistory() {
    historyEl.innerHTML = "";
    state.chats.forEach((c) => {
      const b = document.createElement("button");
      b.type = "button";
      b.className = "fc-hist-item";
      b.setAttribute("aria-current", String(c.id === state.activeChatId));
      const dot = document.createElement("span");
      dot.className = "fc-hist-dot";
      dot.style.background = (MODES[c.domain] && MODES[c.domain].dot) || "var(--signal)";
      const span = document.createElement("span");
      span.className = "fc-hist-title";
      span.textContent = c.title || "Chat";
      b.append(dot, span);
      b.addEventListener("click", () => loadChatIntoView(c.id));
      historyEl.appendChild(b);
    });
  }

  function clearStage() {
    while (activeRafs.length) { try { activeRafs.pop()(); } catch {} }
    messagesEl.querySelectorAll(".fc-msg, .fc-err").forEach((n) => n.remove());
  }

  function loadChatIntoView(id) {
    if (state.busy && state.abortCtrl) state.abortCtrl.abort();
    state.activeChatId = id;
    clearStage();
    const chat = getActiveChat();
    if (!chat || !chat.messages.length) {
      emptyEl.hidden = false;
    } else {
      emptyEl.hidden = true;
      chat.messages.forEach((m) => {
        if (m.role === "user") appendUser(m.content);
        else {
          const card = createAssistant(m.domain || chat.domain || "unified");
          const looksCode = /^\s*(infinite-patch\s+1\b|param\s+(float|vec)|state\s+float|col\s*=|out\s*=|P\s*=|function\s+draw)/m.test(m.content || "") && !/\n- /.test(m.content || "");
          card.setReplyMode(m.domain === "ask" || !looksCode ? "ask" : "code");
          card.update(m.content, true, m.meta || "");
        }
      });
    }
    renderHistory();
    if (window.innerWidth <= 820) root.setAttribute("data-side", "closed");
  }

  function startNewChat() {
    if (state.busy && state.abortCtrl) state.abortCtrl.abort();
    state.activeChatId = null;
    clearStage();
    emptyEl.hidden = false;
    inputEl.value = "";
    autoSize();
    setBusy(false);
    renderHistory();
    scrollEl.scrollTop = 0;
    if (window.innerWidth <= 820) root.setAttribute("data-side", "closed");
    try { inputEl.focus(); } catch {}
  }

  function updateEngineUI() {
    document.querySelectorAll(".fc-model-opt").forEach((b) => {
      b.setAttribute("aria-selected", String(b.dataset.engine === state.engine));
    });
    localInline.hidden = state.engine !== "local";
  }

  function setMode(domain) {
    if (!MODES[domain]) return;
    state.domain = domain;
    document.querySelectorAll(".fc-mode-pill").forEach((b) => {
      b.setAttribute("aria-pressed", String(b.dataset.mode === domain));
    });
  }

  function downloadCode(code, ext) {
    const blob = new Blob([code + "\n"], { type: "text/plain;charset=utf-8" });
    const url = URL.createObjectURL(blob);
    const a = document.createElement("a");
    a.href = url; a.download = "field-coder" + ext;
    document.body.appendChild(a); a.click(); a.remove();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
  }

  function scrollBottom(force) {
    if (force) { scrollEl.scrollTop = scrollEl.scrollHeight; return; }
    const dist = scrollEl.scrollHeight - scrollEl.scrollTop - scrollEl.clientHeight;
    if (dist < 140) scrollEl.scrollTop = scrollEl.scrollHeight;
  }

  function appendUser(text) {
    emptyEl.hidden = true;
    const row = document.createElement("div");
    row.className = "fc-msg fc-msg--user";
    const bub = document.createElement("div");
    bub.className = "fc-user-bubble";
    bub.textContent = text;
    row.appendChild(bub);
    messagesEl.appendChild(row);
    scrollBottom(true);
  }

  function createAssistant(domain) {
    emptyEl.hidden = true;
    const row = document.createElement("div");
    row.className = "fc-msg fc-msg--assistant";
    const av = document.createElement("div");
    av.className = "fc-avatar"; av.innerHTML = ICONS.avatar;
    const body = document.createElement("div");
    body.className = "fc-assistant-body";
    const visual = document.createElement("div");
    visual.className = "fc-visual"; visual.hidden = true;
    const card = document.createElement("div");
    card.className = "fc-code-card";
    const bar = document.createElement("div");
    bar.className = "fc-code-bar";
    const tag = document.createElement("span");
    tag.className = "fc-code-tag";
    const dot = document.createElement("span");
    dot.className = "fc-code-tag-dot";
    dot.style.background = (MODES[domain] && MODES[domain].dot) || "var(--signal)";
    const extSpan = document.createElement("span");
    extSpan.textContent = (MODES[domain] && MODES[domain].ext) || ".field";
    tag.append(dot, extSpan);

    const actions = document.createElement("div");
    actions.className = "fc-code-actions";
    const copyBtn = document.createElement("button");
    copyBtn.type = "button"; copyBtn.className = "fc-act-btn"; copyBtn.title = "Copy"; copyBtn.innerHTML = ICONS.copy;
    const dlBtn = document.createElement("button");
    dlBtn.type = "button"; dlBtn.className = "fc-act-btn"; dlBtn.title = "Download"; dlBtn.innerHTML = ICONS.download;
    const iterBtn = document.createElement("button");
    iterBtn.type = "button"; iterBtn.className = "fc-act-btn"; iterBtn.title = "Iterate"; iterBtn.innerHTML = ICONS.iterate;
    actions.append(copyBtn, dlBtn, iterBtn);
    bar.append(tag, actions);

    const pre = document.createElement("pre");
    pre.className = "fc-code"; pre.textContent = "…";
    const timing = document.createElement("span");
    timing.className = "fc-timing";

    card.append(bar, pre);
    body.append(visual, card, timing);
    row.append(av, body);
    messagesEl.appendChild(row);
    scrollBottom(true);

    let currentCode = "", currentExt = (MODES[domain] && MODES[domain].ext) || ".field", currentMode = state.engine === "local" ? "code" : "ask";
    const proseBox = document.createElement("div");
    proseBox.className = "fc-prose";
    proseBox.hidden = currentMode !== "ask";
    if (currentMode === "ask") card.hidden = true;
    body.insertBefore(proseBox, card);

    copyBtn.addEventListener("click", async () => {
      try {
        await navigator.clipboard.writeText(currentCode);
        fcTrack("fc_copy_code", { fc_surface: "chat_page", fc_engine: state.engine });
        copyBtn.innerHTML = ICONS.check;
        setTimeout(() => (copyBtn.innerHTML = ICONS.copy), 1200);
      } catch {}
    });
    dlBtn.addEventListener("click", () => downloadCode(currentCode, currentExt));
    iterBtn.addEventListener("click", () => {
      setMode("iterate");
      inputEl.value = `${currentCode}\n\nChange: `;
      autoSize(); inputEl.focus();
    });

    return {
      el: row,
      setReplyMode(m) {
        currentMode = m === "ask" ? "ask" : "code";
        if (currentMode === "ask") {
          card.hidden = true; visual.hidden = true; proseBox.hidden = false;
        } else {
          proseBox.hidden = true; card.hidden = false;
        }
      },
      update(raw, done, meta) {
        if (currentMode === "ask") {
          currentCode = String(raw || "");
          proseBox.innerHTML = renderProse(currentCode || "…");
          if (done && meta) timing.textContent = meta;
          scrollBottom();
          return;
        }
        currentCode = stripThinkingAndFences(raw);
        pre.textContent = currentCode || "…";
        currentExt = guessExt(domain, currentCode);
        extSpan.textContent = currentExt;
        if (done) {
          if (meta) timing.textContent = meta;
          visual.innerHTML = ""; visual.hidden = true;
          const canvas = document.createElement("canvas");
          canvas.className = "fc-preview-canvas";
          visual.appendChild(canvas); visual.hidden = false;
          if (!tryCompileFieldPixelPreview(currentCode, canvas)) {
            visual.innerHTML = "";
            if (!tryRenderInfGraph(currentCode, visual)) visual.hidden = true;
          }
        }
        scrollBottom();
      },
    };
  }

  function appendErr(text, isLimit) {
    emptyEl.hidden = true;
    const el = document.createElement("div");
    el.className = isLimit ? "fc-err fc-err--limit" : "fc-err";
    if (isLimit) {
      const p = document.createElement("p");
      p.textContent = text || "You have reached today's free tier limit. This web chat is just the free tier; download Infinite and run Field Coder v7 locally for unlimited offline use.";
      const links = document.createElement("div");
      links.className = "fc-err-links";
      links.innerHTML = '<a href="index.html#download">Download Infinite</a><a href="field-coder.html">Run Field Coder locally</a>';
      el.appendChild(p);
      el.appendChild(links);
    } else {
      el.textContent = text;
    }
    messagesEl.appendChild(el);
    scrollBottom();
  }

  async function streamSSE(response, onDelta) {
    const reader = response.body.getReader(), dec = new TextDecoder("utf-8");
    let buf = "", full = "";
    while (true) {
      const { value, done } = await reader.read();
      if (done) break;
      buf += dec.decode(value, { stream: true });
      const lines = buf.split("\n"); buf = lines.pop() || "";
      for (const line of lines) {
        const tr = line.trim();
        if (!tr.startsWith("data:")) continue;
        const p = tr.slice(5).trim();
        if (p === "[DONE]") return full;
        try {
          const obj = JSON.parse(p);
          const d = obj?.choices?.[0]?.delta?.content ?? obj?.choices?.[0]?.message?.content ?? obj?.response ?? "";
          if (d) { full += d; onDelta(full); }
        } catch {}
      }
    }
    return full;
  }

  function setBusy(v) {
    state.busy = v;
    sendIc.innerHTML = v ? ICONS.stop : ICONS.send;
    sendBtn.title = v ? "Stop" : "Send";
  }

  async function sendMessage(promptText, source) {
    if (state.busy && state.abortCtrl) { state.abortCtrl.abort(); return; }
    const text = (promptText ?? inputEl.value).trim();
    if (!text) return;

    inputEl.value = ""; autoSize(); setBusy(true);
    const domain = state.domain;
    const chat = ensureActiveChat(text, domain);
    const isFirst = chat.messages.length === 0;
    const qParams = {
      fc_surface: "chat_page",
      fc_engine: state.engine,
      fc_domain: domain,
      fc_source: source || "typed",
      query_len: text.length,
      is_first_turn: isFirst,
      page_path: location.pathname,
    };
    if (state.engine !== "local") qParams.query_text = text.slice(0, 100);
    fcTrack("fc_query", qParams);

    appendUser(text);

    const reqMsgs = [
      ...chat.messages.slice(-4).map((m) => ({ role: m.role, content: m.content })),
      { role: "user", content: text },
    ];
    const card = createAssistant(domain);
    const t0 = performance.now();
    let tFirst = 0;

    try {
      state.abortCtrl = new AbortController();
      let res;
      if (state.engine === "local") {
        const base = (localInput.value || state.localUrl).replace(/\/+$/, "");
        localStorage.setItem("fc_local_url", base);
        res = await fetch(base + "/chat/completions", {
          method: "POST",
          headers: { "content-type": "application/json" },
          signal: state.abortCtrl.signal,
          body: JSON.stringify({ model: "field-coder-v7", messages: reqMsgs, temperature: 0.25, max_tokens: 1024, stream: true }),
        });
      } else {
        res = await fetch(API_BASE + "/chat", {
          method: "POST",
          headers: { "content-type": "application/json" },
          signal: state.abortCtrl.signal,
          body: JSON.stringify({ domain, messages: reqMsgs, temperature: 0.25, max_tokens: 1024, stream: true }),
        });
        const fcMode = res.headers.get("x-fc-mode");
        card.setReplyMode(fcMode || "ask");
      }

      if (!res.ok) {
        fcTrack("fc_error", { fc_surface: "chat_page", fc_engine: state.engine, status_code: String(res.status) });
        const err = await res.json().catch(() => ({}));
        card.el.remove();
        const isLimit = res.status === 429;
        appendErr(err.message || (isLimit ? "You have reached today's free tier limit. Download Infinite and run Field Coder v7 locally for unlimited offline use." : "Unavailable"), isLimit);
        return;
      }

      const ct = res.headers.get("content-type") || "";
      let finalRaw = "";
      if (ct.includes("text/event-stream") && res.body) {
        finalRaw = await streamSSE(res, (partial) => {
          if (!tFirst) tFirst = performance.now();
          card.update(partial, false);
        });
      } else {
        const j = await res.json();
        tFirst = performance.now();
        finalRaw = j?.choices?.[0]?.message?.content ?? j?.response ?? "";
      }

      const latencyMs = Math.round(performance.now() - t0);
      const sec = (latencyMs / 1000).toFixed(1);
      const ttft = tFirst ? Math.round(tFirst - t0) : latencyMs;
      const meta = `${ttft} ms · ${sec} s`;
      const replyMode = res.headers.get("x-fc-mode") === "ask" || domain === "ask" ? "ask" : "code";
      const clean = replyMode === "ask" ? String(finalRaw || "").trim() : stripThinkingAndFences(finalRaw);
      card.setReplyMode(replyMode);
      card.update(finalRaw, true, meta);
      fcTrack("fc_reply", {
        fc_surface: "chat_page",
        fc_engine: state.engine,
        fc_reply_mode: replyMode,
        latency_ms: latencyMs,
        reply_len: clean.length,
        status: clean ? "ok" : "empty",
      });
      chat.messages.push(
        { role: "user", content: text },
        { role: "assistant", content: clean, domain: replyMode === "ask" ? "ask" : domain, meta }
      );
      saveChats(state.chats);
    } catch (e) {
      if (e?.name === "AbortError") {
        fcTrack("fc_error", { fc_surface: "chat_page", fc_engine: state.engine, status_code: "aborted" });
      } else {
        fcTrack("fc_error", { fc_surface: "chat_page", fc_engine: state.engine, status_code: "network" });
        card.el.remove();
        appendErr(state.engine === "local" ? "127.0.0.1:8099 offline" : "Connection error");
      }
    } finally {
      state.abortCtrl = null;
      setBusy(false);
    }
  }

  async function checkHealth() {
    try {
      const r = await fetch(API_BASE + "/health");
      if (!r.ok) throw new Error();
      const d = await r.json();
      state.cloudConfigured = Boolean(d.cloud_configured);
      if (typeof d.daily_limit === "number") state.dailyLimit = d.daily_limit;
      if (typeof d.remaining === "number") state.remaining = d.remaining;
    } catch { state.cloudConfigured = false; }
    updateEngineUI();
  }

  async function testLocal() {
    const base = (localInput.value || state.localUrl).replace(/\/+$/, "");
    localStorage.setItem("fc_local_url", base);
    localDot.className = "fc-dot fc-dot--off";
    try {
      const r = await fetch(base + "/models");
      localDot.className = r.ok ? "fc-dot" : "fc-dot fc-dot--off";
    } catch {}
  }

  function autoSize() {
    inputEl.style.height = "auto";
    inputEl.style.height = Math.min(inputEl.scrollHeight, 144) + "px";
  }

  // Starter tiles
  TILES.forEach((t) => {
    const b = document.createElement("button");
    b.type = "button"; b.className = "fc-tile";
    b.innerHTML = `<span class="fc-tile-ic">${t.icon}</span><span class="fc-tile-label"></span>`;
    b.querySelector(".fc-tile-label").textContent = t.label;
    b.addEventListener("click", () => { setMode(t.domain); sendMessage(t.prompt, "chip"); });
    tilesEl.appendChild(b);
  });

  // Sidebar & model dropdown
  const toggleSide = () => {
    const cur = root.getAttribute("data-side") === "open" ? "closed" : "open";
    root.setAttribute("data-side", cur);
  };
  sideOpenBtn.addEventListener("click", toggleSide);
  sideCloseBtn.addEventListener("click", () => root.setAttribute("data-side", "closed"));
  if (window.innerWidth > 1080) root.setAttribute("data-side", "open");
  window.addEventListener("resize", () => {
    if (window.innerWidth <= 820 && root.getAttribute("data-side") === "open") root.setAttribute("data-side", "closed");
  });
  if (scrim) scrim.addEventListener("click", () => root.setAttribute("data-side", "closed"));
  document.addEventListener("click", (e) => {
    if (window.innerWidth <= 820 && root.getAttribute("data-side") === "open" && !e.target.closest("#fc-side") && !e.target.closest("#fc-side-open")) {
      root.setAttribute("data-side", "closed");
    }
  });

  modelBtn.addEventListener("click", (e) => {
    e.stopPropagation();
    const open = modelMenu.hidden;
    modelMenu.hidden = !open;
    modelBtn.setAttribute("aria-expanded", String(open));
  });
  if (scrim) scrim.addEventListener("click", () => root.setAttribute("data-side", "closed"));
  document.addEventListener("click", (e) => {
    if (!modelMenu.hidden && !modelMenu.contains(e.target) && e.target !== modelBtn) {
      modelMenu.hidden = true;
      modelBtn.setAttribute("aria-expanded", "false");
    }
  });

  document.querySelectorAll(".fc-model-opt").forEach((b) => {
    b.addEventListener("click", () => {
      if (state.engine !== b.dataset.engine) {
        fcTrack("fc_engine_switch", { fc_surface: "chat_page", fc_engine: b.dataset.engine });
      }
      state.engine = b.dataset.engine;
      updateEngineUI();
      if (state.engine === "cloud") {
        modelMenu.hidden = true;
        modelBtn.setAttribute("aria-expanded", "false");
      }
    });
  });

  document.querySelectorAll(".fc-mode-pill").forEach((b) => {
    b.addEventListener("click", () => setMode(b.dataset.mode));
  });

  sendBtn.addEventListener("click", () => sendMessage(null, "typed"));
  inputEl.addEventListener("input", autoSize);
  inputEl.addEventListener("keydown", (e) => {
    if (e.key === "Enter" && !e.shiftKey) { e.preventDefault(); sendMessage(null, "typed"); }
  });
  clearBtn.addEventListener("click", () => { fcTrack("fc_new_chat", { fc_surface: "chat_page" }); startNewChat(); });
  newChatBtn.addEventListener("click", () => { fcTrack("fc_new_chat", { fc_surface: "chat_page" }); startNewChat(); });

  localInput.value = state.localUrl;
  localTestBtn.addEventListener("click", testLocal);

  initOrbCanvas();
  renderHistory();
  setMode("unified");
  updateEngineUI();
  checkHealth();
})();
