/* Site-wide floating Field Coder orb & glass mini-chat widget.
 * Shares localStorage history ("fc_web_chats_v1") with field-coder-chat.html.
 * Infinite, by Naman Soni (n1m21n), https://infinitedevices.org */
(function () {
  "use strict";
  if (document.getElementById("fc-app") || document.getElementById("fcw-fab")) return;

  var API_BASE = (location.hostname === "127.0.0.1" || location.hostname === "localhost")
    ? "https://infinitedevices.org/api/field-coder"
    : "/api/field-coder";
  var STORAGE_KEY = "fc_web_chats_v1";

  var scriptEl = document.currentScript || document.querySelector('script[src*="fc-widget.js"]');
  var prefix = "";
  if (scriptEl && scriptEl.getAttribute("src")) {
    var m = scriptEl.getAttribute("src").match(/^((?:\.\.\/)*)fc-widget\.js/);
    if (m) prefix = m[1];
  }

  var _gid = 0;
  function makeMarkSvg() {
    var id = "fcw-g-" + (++_gid);
    return '<svg viewBox="0 0 32 16" fill="none" aria-hidden="true">' +
      '<defs><linearGradient id="' + id + '" x1="2" y1="8" x2="30" y2="8" gradientUnits="userSpaceOnUse">' +
      '<stop offset="0%" stop-color="#FF6B35"/><stop offset="100%" stop-color="#A7B1FF"/></linearGradient></defs>' +
      '<path d="M8.5 3.2C5.3 3.2 3 5.3 3 8s2.3 4.8 5.5 4.8c4.1 0 6.8-9.6 11-9.6 3.2 0 5.5 2.1 5.5 4.8s-2.3 4.8-5.5 4.8c-4.1 0-6.8-9.6-11-9.6Z" stroke="url(#' + id + ')" stroke-width="2.7" stroke-linecap="round"/></svg>';
  }
  var CLOSE_SVG = '<svg viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.9" stroke-linecap="round" aria-hidden="true"><path d="m5.5 5.5 9 9M14.5 5.5l-9 9"/></svg>';
  var EXPAND_SVG = '<svg viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M12 3.5h4.5V8M16.5 3.5l-5.5 5.5M8 16.5H3.5V12M3.5 16.5 9 11"/></svg>';
  var SEND_SVG = '<svg viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M10 15.5V4.5M5.5 9 10 4.5 14.5 9"/></svg>';
  var STOP_SVG = '<svg viewBox="0 0 20 20" aria-hidden="true"><rect x="6" y="6" width="8" height="8" rx="1.6" fill="currentColor"/></svg>';
  var COPY_SVG = '<svg viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><rect x="7" y="7" width="9" height="9" rx="2"/><path d="M13 7V5a2 2 0 0 0-2-2H5a2 2 0 0 0-2 2v6a2 2 0 0 0 2 2h2"/></svg>';
  var CHECK_SVG = '<svg viewBox="0 0 20 20" fill="none" stroke="var(--cat-source)" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M4.5 10.5 8.2 14.2 15.5 6.5"/></svg>';

  // Minimal 3D-feel isometric icons for the 4 quick chips
  var IC_SUM = '<svg viewBox="0 0 24 24" fill="none" aria-hidden="true"><rect x="4" y="4" width="16" height="16" rx="5" fill="var(--signal)" fill-opacity="0.22"/><path d="M8 9h8M8 12.5h8M8 16h5" stroke="var(--signal)" stroke-width="1.9" stroke-linecap="round"/></svg>';
  var IC_KEY = '<svg viewBox="0 0 24 24" fill="none" aria-hidden="true"><rect x="3" y="6" width="18" height="12" rx="4" fill="var(--cat-3d)" fill-opacity="0.22"/><rect x="6.5" y="9.5" width="3" height="2.4" rx="0.7" fill="var(--cat-3d)"/><rect x="10.5" y="9.5" width="3" height="2.4" rx="0.7" fill="var(--cat-3d)"/><rect x="14.5" y="9.5" width="3" height="2.4" rx="0.7" fill="var(--cat-3d)"/><rect x="7.5" y="13.5" width="9" height="2" rx="0.9" fill="var(--cat-3d)"/></svg>';
  var IC_SHAD = '<svg viewBox="0 0 24 24" fill="none" aria-hidden="true"><circle cx="12" cy="12" r="9" fill="var(--cat-source)" fill-opacity="0.22"/><circle cx="12" cy="12" r="5" stroke="var(--cat-source)" stroke-width="1.8"/><circle cx="12" cy="12" r="2" fill="var(--cat-source)"/></svg>';
  var IC_HELP = '<svg viewBox="0 0 24 24" fill="none" aria-hidden="true"><circle cx="12" cy="12" r="9" fill="var(--accent)" fill-opacity="0.22"/><path d="M9.6 9.5a2.5 2.5 0 1 1 3.7 2.2c-.8.45-1.3 1-1.3 1.9" stroke="var(--accent)" stroke-width="1.9" stroke-linecap="round"/><circle cx="12" cy="16.6" r="1.1" fill="var(--accent)"/></svg>';

  var CHIPS = [
    { label: "Summarize page", domain: "ask", icon: IC_SUM, prompt: "Summarize this page in 4 short bullets." },
    { label: "Shortcuts", domain: "ask", icon: IC_KEY, prompt: "List the most useful Infinite keyboard shortcuts (canvas, 2D view, 3D view, timeline)." },
    { label: "How to start", domain: "ask", icon: IC_HELP, prompt: "How do I start in Infinite and make my first sound and visual?" },
    { label: "Plasma shader", domain: "visual", icon: IC_SHAD, prompt: "Write a compact Field Pixel shader for glowing concentric plasma rings." }
  ];

  function loadChats() {
    try { return JSON.parse(localStorage.getItem(STORAGE_KEY) || "[]") || []; } catch (e) { return []; }
  }
  function saveChats(arr) {
    try { localStorage.setItem(STORAGE_KEY, JSON.stringify(arr.slice(0, 20))); } catch (e) {}
  }

  function escHtml(s) {
    return String(s).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;");
  }

  function renderRich(text) {
    var src = String(text || "").replace(/<think>[\s\S]*?<\/think>\s*/gi, "").trim();
    if (!src) return "";
    // Code-only replies (no prose) get wrapped in one code box
    var looksPureCode = !/\[.+?\]\(https?:/.test(src) && !/^[-*] /m.test(src) &&
      (/^\s*infinite-patch\s+1\b/m.test(src) || /^\s*(param\s+(float|vec)|state\s+float|col\s*=|out\s*=|P\s*=|function\s+draw)/m.test(src));
    if (looksPureCode && src.indexOf("```") === -1) {
      return codeBlockHtml(src);
    }
    var parts = src.split(/(```[a-zA-Z0-9._-]*\n[\s\S]*?```)/g);
    return parts.map(function (seg) {
      var fm = seg.match(/^```[a-zA-Z0-9._-]*\n([\s\S]*?)```$/);
      if (fm) return codeBlockHtml(fm[1].replace(/\n$/, ""));
      return proseHtml(seg);
    }).join("");
  }

  function codeBlockHtml(code) {
    return '<div class="fcw-code-wrap"><pre>' + escHtml(code) + '</pre>' +
      '<button type="button" class="fcw-copy" aria-label="Copy code">' + COPY_SVG + '</button></div>';
  }

  function proseHtml(block) {
    var lines = block.trim().split("\n");
    var out = [], inList = false;
    function inline(l) {
      var s = escHtml(l);
      s = s.replace(/\*\*(.+?)\*\*/g, "<strong>$1</strong>");
      s = s.replace(/`([^`]+)`/g, "<code>$1</code>");
      s = s.replace(/\[([^\]]+)\]\((https?:\/\/[^\s)]+|\/[^\s)]+)\)/g, function (_, lab, href) {
        var safe = /^https?:\/\//.test(href) ? href : "https://infinitedevices.org" + href;
        return '<a href="' + safe + '" target="_blank" rel="noopener">' + lab + '</a>';
      });
      return s;
    }
    lines.forEach(function (raw) {
      var l = raw.trim();
      if (!l) { if (inList) { out.push("</ul>"); inList = false; } return; }
      if (/^[-*]\s+/.test(l) || /^\d+\.\s+/.test(l)) {
        if (!inList) { out.push("<ul>"); inList = true; }
        out.push("<li>" + inline(l.replace(/^([-*]|\d+\.)\s+/, "")) + "</li>");
      } else {
        if (inList) { out.push("</ul>"); inList = false; }
        out.push("<p>" + inline(l) + "</p>");
      }
    });
    if (inList) out.push("</ul>");
    return out.join("");
  }

  function getPageContext() {
    var main = document.querySelector("main") || document.body;
    var excerpt = (main.innerText || "").replace(/\s+/g, " ").trim().slice(0, 1400);
    return { title: document.title.slice(0, 120), url: location.href.slice(0, 240), excerpt: excerpt };
  }

  // Build DOM
  var fab = document.createElement("button");
  fab.type = "button";
  fab.id = "fcw-fab";
  fab.className = "fcw-fab";
  fab.setAttribute("aria-label", "Ask Field Coder");
  fab.setAttribute("aria-expanded", "false");
  fab.setAttribute("aria-controls", "fcw-panel");
  fab.innerHTML = '<span class="fcw-ic-open">' + makeMarkSvg() + '</span><span class="fcw-ic-close">' + CLOSE_SVG + '</span><span class="fcw-fab-dot" aria-hidden="true"></span>';

  var panel = document.createElement("section");
  panel.id = "fcw-panel";
  panel.className = "fcw-panel";
  panel.setAttribute("role", "dialog");
  panel.setAttribute("aria-label", "Field Coder chat");
  panel.hidden = true;
  panel.innerHTML =
    '<div class="fcw-grab" aria-hidden="true"></div>' +
    '<header class="fcw-head">' +
      '<div class="fcw-brand"><span class="fcw-orb-mini">' + makeMarkSvg() + '</span><span class="fcw-title">Field Coder</span></div>' +
      '<div class="fcw-head-acts">' +
        '<a class="fcw-ibtn" href="' + prefix + 'field-coder-chat.html" title="Open full chat" aria-label="Open full chat">' + EXPAND_SVG + '</a>' +
        '<button type="button" class="fcw-ibtn" data-fcw-close title="Close" aria-label="Close">' + CLOSE_SVG + '</button>' +
      '</div>' +
    '</header>' +
    '<div class="fcw-body" id="fcw-body">' +
      '<div class="fcw-empty" id="fcw-empty">' +
        '<div class="fcw-empty-orb">' + makeMarkSvg() + '</div>' +
        '<p>Ask anything about Infinite</p>' +
        '<div class="fcw-chips">' + CHIPS.map(function (c, i) {
          return '<button type="button" class="fcw-chip" data-chip="' + i + '">' + c.icon + '<span>' + c.label + '</span></button>';
        }).join("") + '</div>' +
      '</div>' +
    '</div>' +
    '<footer class="fcw-foot">' +
      '<div class="fcw-compose">' +
        '<textarea class="fcw-input" id="fcw-input" rows="1" placeholder="Ask docs, shortcuts, or code…"></textarea>' +
        '<div class="fcw-cbar">' +
          '<div class="fcw-modes" role="group" aria-label="Mode">' +
            '<button type="button" class="fcw-mode" data-m="unified" aria-pressed="true">Auto</button>' +
            '<button type="button" class="fcw-mode" data-m="ask" aria-pressed="false">Docs</button>' +
            '<button type="button" class="fcw-mode" data-m="visual" aria-pressed="false">Code</button>' +
          '</div>' +
          '<button type="button" class="fcw-send" id="fcw-send" aria-label="Send">' + SEND_SVG + '</button>' +
        '</div>' +
      '</div>' +
    '</footer>';

  document.body.appendChild(fab);
  document.body.appendChild(panel);

  var bodyEl = panel.querySelector("#fcw-body");
  var emptyEl = panel.querySelector("#fcw-empty");
  var inputEl = panel.querySelector("#fcw-input");
  var sendBtn = panel.querySelector("#fcw-send");
  var mode = "unified", busy = false, abortCtrl = null, chatId = null;
  var chats = loadChats();

  function setOpen(on) {
    panel.hidden = !on;
    fab.setAttribute("aria-expanded", on ? "true" : "false");
    if (on) setTimeout(function () { inputEl.focus(); }, 60);
  }
  function setMode(m) {
    mode = m;
    panel.querySelectorAll(".fcw-mode").forEach(function (b) {
      b.setAttribute("aria-pressed", b.dataset.m === m ? "true" : "false");
    });
  }
  function ensureChat(title) {
    if (!chatId) {
      chatId = "w_" + Date.now();
      chats.unshift({ id: chatId, title: title.slice(0, 32), domain: mode, messages: [] });
      saveChats(chats);
    }
    return chats.find(function (c) { return c.id === chatId; }) || chats[0];
  }
  function scrollBot() { bodyEl.scrollTop = bodyEl.scrollHeight; }
  function bindCopy(root) {
    root.querySelectorAll(".fcw-copy").forEach(function (btn) {
      if (btn.dataset.bound) return;
      btn.dataset.bound = "1";
      btn.addEventListener("click", function () {
        var pre = btn.parentElement.querySelector("pre");
        if (!pre) return;
        navigator.clipboard.writeText(pre.textContent || "").then(function () {
          btn.innerHTML = CHECK_SVG;
          setTimeout(function () { btn.innerHTML = COPY_SVG; }, 1200);
        }).catch(function () {});
      });
    });
  }

  async function send(text, forceDomain) {
    if (busy && abortCtrl) { abortCtrl.abort(); return; }
    var q = (text != null ? text : inputEl.value).trim();
    if (!q) return;
    inputEl.value = ""; inputEl.style.height = "auto";
    emptyEl.hidden = true;
    var dom = forceDomain || mode;
    var chat = ensureChat(q);

    var uEl = document.createElement("div");
    uEl.className = "fcw-msg user";
    uEl.textContent = q;
    bodyEl.appendChild(uEl);

    var bEl = document.createElement("div");
    bEl.className = "fcw-msg bot";
    bEl.innerHTML = "<p>…</p>";
    bodyEl.appendChild(bEl);
    scrollBot();

    var reqMsgs = chat.messages.slice(-4).map(function (m) { return { role: m.role, content: m.content }; });
    reqMsgs.push({ role: "user", content: q });

    busy = true;
    sendBtn.innerHTML = STOP_SVG;
    try {
      abortCtrl = new AbortController();
      var res = await fetch(API_BASE + "/chat", {
        method: "POST",
        headers: { "content-type": "application/json" },
        signal: abortCtrl.signal,
        body: JSON.stringify({ domain: dom, messages: reqMsgs, page: getPageContext(), max_tokens: 720, stream: true })
      });
      if (!res.ok) {
        var errJ = await res.json().catch(function () { return {}; });
        bEl.remove();
        var eEl = document.createElement("div");
        eEl.className = "fcw-err";
        eEl.textContent = errJ.message || (res.status === 429 ? "Daily limit reached" : "Unavailable right now");
        bodyEl.appendChild(eEl);
        scrollBot();
        return;
      }
      var reader = res.body.getReader(), dec = new TextDecoder("utf-8"), buf = "", full = "";
      while (true) {
        var step = await reader.read();
        if (step.done) break;
        buf += dec.decode(step.value, { stream: true });
        var lines = buf.split("\n"); buf = lines.pop() || "";
        for (var i = 0; i < lines.length; i++) {
          var tr = lines[i].trim();
          if (tr.indexOf("data:") !== 0) continue;
          var p = tr.slice(5).trim();
          if (p === "[DONE]") break;
          try {
            var o = JSON.parse(p);
            var d = (o && o.choices && o.choices[0] && o.choices[0].delta && o.choices[0].delta.content) || o.response || "";
            if (d) { full += d; bEl.innerHTML = renderRich(full); bindCopy(bEl); scrollBot(); }
          } catch (e) {}
        }
      }
      if (!full) bEl.innerHTML = "<p>No reply returned.</p>";
      chat.messages.push({ role: "user", content: q }, { role: "assistant", content: full, domain: dom });
      saveChats(chats);
    } catch (e) {
      if (e && e.name !== "AbortError") {
        bEl.remove();
        var eEl2 = document.createElement("div");
        eEl2.className = "fcw-err";
        eEl2.textContent = "Connection error";
        bodyEl.appendChild(eEl2);
      }
    } finally {
      busy = false; abortCtrl = null; sendBtn.innerHTML = SEND_SVG;
    }
  }

  fab.addEventListener("click", function () { setOpen(panel.hidden); });
  panel.querySelector("[data-fcw-close]").addEventListener("click", function () { setOpen(false); });
  panel.querySelectorAll(".fcw-mode").forEach(function (b) {
    b.addEventListener("click", function () { setMode(b.dataset.m); });
  });
  panel.querySelectorAll("[data-chip]").forEach(function (b) {
    b.addEventListener("click", function () {
      var c = CHIPS[Number(b.dataset.chip)];
      if (c) send(c.prompt, c.domain);
    });
  });
  sendBtn.addEventListener("click", function () { send(); });
  inputEl.addEventListener("input", function () {
    inputEl.style.height = "auto";
    inputEl.style.height = Math.min(92, inputEl.scrollHeight) + "px";
  });
  inputEl.addEventListener("keydown", function (e) {
    if (e.key === "Enter" && !e.shiftKey) { e.preventDefault(); send(); }
  });
  document.addEventListener("keydown", function (e) {
    if (e.key === "Escape" && !panel.hidden) setOpen(false);
  });
})();
