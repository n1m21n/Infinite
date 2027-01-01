// download.html: pick the visitor's platform tab, handle phone/tablet visitors, and wire copy-link + tracking.
(() => {
  const tabs = [...document.querySelectorAll('.dl-tabs [role="tab"]')];
  const show = (id) => tabs.forEach((t) => {
    const on = t.id === id;
    t.setAttribute('aria-selected', String(on));
    const panel = document.getElementById(t.getAttribute('aria-controls'));
    if (panel) panel.hidden = !on;
  });
  tabs.forEach((t) => t.addEventListener('click', () => show(t.id)));

  const ua = (navigator.userAgent || '').toLowerCase();
  const isMobile = /iphone|ipad|ipod|android|mobile|windows phone/.test(ua)
    || (navigator.platform === 'MacIntel' && navigator.maxTouchPoints > 1);
  const p = ((navigator.userAgentData && navigator.userAgentData.platform) || navigator.platform || ua).toLowerCase();
  const arm = /arm|aarch/.test(ua);

  const mobCard = document.getElementById('dl-mobile-card');
  if (isMobile) {
    if (mobCard) mobCard.hidden = false;
    show('tab-mac');
  } else if (p.includes('win')) {
    show('tab-win');
    if (arm) {
      const b = document.getElementById('win-primary-dl');
      if (b) b.href = b.href.replace('x64', 'ARM64');
      const m = document.getElementById('win-dl-meta');
      if (m) m.textContent = 'ARM64 (preview) · Windows 11';
    }
  } else if (p.includes('linux')) {
    show('tab-linux');
    if (arm) {
      const b = document.getElementById('linux-primary-dl');
      if (b) b.href = b.href.replace('x86_64', 'aarch64');
      const m = document.getElementById('linux-dl-meta');
      if (m) m.textContent = 'AppImage · aarch64 · no libfuse2 needed';
    }
  } else {
    show('tab-mac');
  }

  document.querySelectorAll('[data-copy-dl]').forEach((btn) => {
    btn.addEventListener('click', async () => {
      const url = btn.getAttribute('data-copy-dl') || location.href;
      const orig = btn.textContent;
      try {
        await navigator.clipboard.writeText(url);
      } catch {
        const ta = document.createElement('textarea');
        ta.value = url;
        ta.style.position = 'fixed';
        ta.style.opacity = '0';
        document.body.appendChild(ta);
        ta.select();
        document.execCommand('copy');
        ta.remove();
      }
      btn.textContent = 'Link copied';
      if (typeof window.gtag === 'function') window.gtag('event', 'mobile_copy_link', { from: 'download' });
      setTimeout(() => { btn.textContent = orig; }, 2200);
    });
  });

  document.querySelectorAll('[data-dl-track]').forEach((a) => {
    a.addEventListener('click', () => {
      if (typeof window.gtag === 'function') {
        window.gtag('event', 'download_click', { os: a.getAttribute('data-dl-track'), from: 'download_page' });
      }
    });
  });

  const em = document.querySelector('[data-dl-email]');
  if (em) {
    em.addEventListener('click', () => {
      if (typeof window.gtag === 'function') window.gtag('event', 'mobile_email_share', { from: 'download' });
    });
  }
})();

