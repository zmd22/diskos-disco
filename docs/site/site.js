'use strict';
/* No autoplay, tracking or external libraries. The page works without JavaScript. */
{
  /* Screens open larger in a dialog; without it the link opens the picture. */
  const dialog = document.querySelector('.screen-dialog');
  if (typeof dialog.showModal === 'function') {
    const big = dialog.querySelector('img');
    document.querySelectorAll('a[data-caption]').forEach(a => a.addEventListener('click', e => {
      e.preventDefault();
      big.src = a.href;
      big.alt = a.querySelector('img').alt;
      dialog.querySelector('p').textContent = a.dataset.caption;
      dialog.showModal();
    }));
    dialog.querySelector('.dialog-close').addEventListener('click', () => dialog.close());
    dialog.addEventListener('click', e => { if (e.target === dialog) dialog.close(); });
  }

  /* Tide: a cover colour recolours the whole section, as it does on the Disc. */
  const tide = document.querySelector('.tide');
  const device = tide.querySelector('.device');
  const covers = [...tide.querySelectorAll('[data-pair]')];
  covers.forEach(b => b.addEventListener('click', () => {
    tide.style.setProperty('--air', b.dataset.air);
    tide.style.setProperty('--water', b.dataset.water);
    device.href = device.firstElementChild.src = `site/tide/${b.dataset.pair}.webp`;
    device.firstElementChild.alt = `Tide, Now Playing, with a ${b.dataset.pair} cover`;
    covers.forEach(c => c.setAttribute('aria-pressed', String(c === b)));
  }));

  /* Blink: the eyes follow the pointer while they are on screen. */
  const eyes = document.querySelector('.eyes');
  if (!matchMedia('(prefers-reduced-motion:reduce)').matches) {
    const look = e => {
      for (const eye of eyes.children) {
        const r = eye.getBoundingClientRect();
        const x = e.clientX - r.left - r.width / 2, y = e.clientY - r.top - r.height / 2;
        const k = 38 / Math.max(Math.hypot(x, y), r.width / 2);
        eye.firstElementChild.style.setProperty('--x', `${x * k}%`);
        eye.firstElementChild.style.setProperty('--y', `${y * k}%`);
      }
    };
    new IntersectionObserver(([entry]) => {
      if (entry.isIntersecting) addEventListener('pointermove', look, { passive: true });
      else removeEventListener('pointermove', look);
    }).observe(eyes);
  }
}
