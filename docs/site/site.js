'use strict';
/* No autoplay, tracking or external libraries. Without JavaScript every theme shows, one after another. */
document.documentElement.classList.add('js');

const dialog = document.querySelector('.screen-dialog');
function enlarge(src, alt, caption) {
  if (!dialog || typeof dialog.showModal !== 'function') return false;
  const img = dialog.querySelector('img');
  img.src = src; img.alt = alt;
  dialog.querySelector('p').textContent = caption;
  dialog.showModal();
  return true;
}
if (dialog) {
  dialog.querySelector('.dialog-close').addEventListener('click', () => dialog.close());
  dialog.addEventListener('click', e => { if (e.target === dialog) dialog.close(); });
}

/* Left/right arrows move between buttons in a group. */
function arrowKeys(group, buttons, activate) {
  group.addEventListener('keydown', e => {
    if (e.key !== 'ArrowLeft' && e.key !== 'ArrowRight') return;
    const enabled = buttons.filter(b => !b.disabled);
    const i = enabled.indexOf(document.activeElement);
    if (i < 0) return;
    e.preventDefault();
    const next = enabled[(i + (e.key === 'ArrowRight' ? 1 : -1) + enabled.length) % enabled.length];
    activate(next); next.focus();
  });
}

/* Theme viewer: one panel per theme, with screens and (for Zune and Graphite) colour variants. */
(() => {
  const tabs = [...document.querySelectorAll('.theme-tabs [role=tab]')];
  const panels = tabs.map(t => document.getElementById(t.getAttribute('aria-controls')));
  if (!tabs.length) return;

  panels.forEach(panel => {
    const pattern = panel.dataset.pattern;
    const name = panel.querySelector('.theme-name').textContent;
    const link = panel.querySelector('.viewer-disc');
    const big = link.querySelector('img');
    const shots = [...panel.querySelectorAll('[data-shot]')];
    const swatches = [...panel.querySelectorAll('[data-variant]')];
    const swatchName = panel.querySelector('.swatch-name');
    let shot = shots[0].dataset.shot;
    let variant = panel.dataset.variant || '';
    const src = s => pattern.replace('{v}', variant).replace('{s}', s);
    const allowed = s => {
      const sw = swatches.find(b => b.dataset.variant === variant);
      return !sw || !sw.dataset.only || sw.dataset.only.split(' ').includes(s);
    };
    const label = () => {
      const b = shots.find(b => b.dataset.shot === shot);
      const v = swatches.find(b => b.dataset.variant === variant);
      return [name, b.querySelector('span').textContent, v && v.getAttribute('aria-label')].filter(Boolean).join(' · ');
    };
    function render() {
      if (!allowed(shot)) shot = shots.find(b => allowed(b.dataset.shot)).dataset.shot;
      big.src = link.href = src(shot);
      big.alt = label();
      link.setAttribute('aria-label', `Enlarge ${label()}`);
      shots.forEach(b => {
        b.setAttribute('aria-pressed', String(b.dataset.shot === shot));
        b.disabled = !allowed(b.dataset.shot);
        if (variant && !b.disabled) b.querySelector('img').src = src(b.dataset.shot);
      });
      swatches.forEach(b => b.setAttribute('aria-pressed', String(b.dataset.variant === variant)));
      const sw = swatches.find(b => b.dataset.variant === variant);
      if (sw) {
        panel.style.setProperty('--accent', sw.dataset.accent || sw.style.getPropertyValue('--swatch'));
        if (swatchName) swatchName.textContent = sw.getAttribute('aria-label');
      }
    }
    const pickShot = b => { shot = b.dataset.shot; render(); };
    const pickVariant = b => { variant = b.dataset.variant; render(); };
    shots.forEach(b => b.addEventListener('click', () => pickShot(b)));
    swatches.forEach(b => b.addEventListener('click', () => pickVariant(b)));
    if (shots.length) arrowKeys(shots[0].parentElement, shots, pickShot);
    if (swatches.length) arrowKeys(swatches[0].parentElement, swatches, pickVariant);
    link.addEventListener('click', e => { if (enlarge(link.href, big.alt, label())) e.preventDefault(); });
  });

  function select(tab, focus) {
    tabs.forEach((t, i) => {
      const on = t === tab;
      t.setAttribute('aria-selected', String(on));
      t.tabIndex = on ? 0 : -1;
      panels[i].hidden = !on;
    });
    if (focus) tab.focus();
  }
  tabs.forEach(t => t.addEventListener('click', () => select(t)));
  document.querySelector('.theme-tabs').addEventListener('keydown', e => {
    const i = tabs.indexOf(document.activeElement);
    if (i < 0) return;
    let j = null;
    if (e.key === 'ArrowRight') j = (i + 1) % tabs.length;
    else if (e.key === 'ArrowLeft') j = (i - 1 + tabs.length) % tabs.length;
    else if (e.key === 'Home') j = 0;
    else if (e.key === 'End') j = tabs.length - 1;
    if (j === null) return;
    e.preventDefault(); select(tabs[j], true);
  });

  /* Links such as #zune or #graphite open that theme. */
  function fromHash() {
    const i = panels.findIndex(p => '#' + p.id === location.hash);
    if (i < 0) return select(tabs.find(t => t.getAttribute('aria-selected') === 'true') || tabs[0]);
    select(tabs[i]);
    document.getElementById('themes').scrollIntoView();
  }
  window.addEventListener('hashchange', fromHash);
  fromHash();
})();

/* Library cards: switch between a few captures. */
document.querySelectorAll('[data-gallery]').forEach(card => {
  const link = card.querySelector('.card-disc');
  const image = link.querySelector('img');
  const buttons = [...card.querySelectorAll('[data-image]')];
  const pick = button => {
    image.src = link.href = button.dataset.image;
    image.alt = button.dataset.caption;
    buttons.forEach(b => b.setAttribute('aria-pressed', String(b === button)));
  };
  buttons.forEach(b => b.addEventListener('click', () => pick(b)));
  arrowKeys(buttons[0].parentElement, buttons, pick);
  link.addEventListener('click', e => { if (enlarge(link.href, image.alt, image.alt)) e.preventDefault(); });
});

/* Video chapters. */
(() => {
  const v = document.querySelector('.showcase-video'); if (!v) return;
  const btns = [...document.querySelectorAll('.chapters button')];
  const times = btns.map(b => +b.dataset.t);
  btns.forEach(b => b.addEventListener('click', () => { v.currentTime = +b.dataset.t; v.play().catch(() => {}); }));
  v.addEventListener('timeupdate', () => {
    let k = -1; times.forEach((t, i) => { if (v.currentTime >= t - 0.2) k = i; });
    btns.forEach((b, i) => b.classList.toggle('active', i === k && v.currentTime > 0));
  });
})();
