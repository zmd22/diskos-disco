'use strict';
/* The mirror ball, its light, and the larger screens. No tracking or external libraries.
   The page works without JavaScript: the ball is then a still picture. */
{
  const THEMES = [['blink', 'Blink'], ['braun', 'Braun'], ['disco', 'Disco'], ['dunkel', 'Dunkel'],
    ['graphite', 'Graphite'], ['null', 'Null'], ['peek', 'Peek'], ['ring', 'Ring'], ['squash', 'Squash'], ['stone', 'Stone'], ['tide', 'Tide'], ['zune', 'Zune']];
  const N = THEMES.length, PI = Math.PI;
  const mod = n => ((n % N) + N) % N;
  const calm = matchMedia('(prefers-reduced-motion:reduce)');

  /* ---- Screens open larger in a dialog; without it the link opens the picture. ---- */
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
    dialog.addEventListener('click', e => { if (e.target === dialog || e.target.closest('button')) dialog.close(); });
  }

  /* A film plays while it can be seen, unless you paused it or prefer less motion. */
  const film = (v, button, what) => {
    let on = !calm.matches, seen = false;
    v.controls = false;
    const apply = () => {
      button.textContent = on ? 'Pause' : 'Play';
      button.setAttribute('aria-label', `${on ? 'Pause' : 'Play'} the ${what}`);
      if (on && seen && !document.hidden) v.play().catch(() => {}); else v.pause();
    };
    const set = x => { on = x; apply(); };
    button.addEventListener('click', () => set(!on));
    document.addEventListener('visibilitychange', apply);
    new IntersectionObserver(([e]) => { seen = e.isIntersecting; apply(); }, { threshold: .15 }).observe(v);
    return set;
  };

  /* The film in the hero: the buttons jump to a part, and show which one is on. */
  {
    const reel = document.getElementById('reel'), v = reel.querySelector('video'), parts = [...reel.querySelectorAll('[data-at]')];
    const set = film(v, reel.querySelector('.hold'), 'film');
    reel.querySelector('.pick').hidden = false;
    const mark = () => {
      const now = parts.filter(b => v.currentTime >= b.dataset.at - .3).pop() || parts[0];
      parts.forEach(b => b.setAttribute('aria-pressed', String(b === now)));
    };
    v.addEventListener('timeupdate', mark);
    v.addEventListener('seeked', mark);
    parts.forEach(b => b.addEventListener('click', () => { v.currentTime = Number(b.dataset.at); if (!calm.matches) set(true); }));
  }

  /* Ring: the sun goes round by itself until you take it, on the Disc or with the slider. */
  {
    const day = document.getElementById('day'), v = day.querySelector('video'), slider = document.getElementById('sun'), disc = day.querySelector('.disc');
    const set = film(v, day.querySelector('.hold'), 'sun'), END = 4;
    day.querySelector('.sun').hidden = false;
    let want = -1, again = 0;
    const text = q => { slider.setAttribute('aria-valuetext', `${Math.round(q * 100)}% of the song`); };
    const seek = () => { if (want >= 0 && !v.seeking) { const t = want; want = -1; v.currentTime = t; } };
    const to = q => { set(false); clearTimeout(again); slider.value = Math.round(q * 1000); text(q); want = Math.min(q, .9999) * END; seek(); };
    v.addEventListener('seeked', seek);
    v.addEventListener('timeupdate', () => { if (!v.paused) { slider.value = Math.round(v.currentTime / END * 1000); text(Math.min(1, v.currentTime / END)); } });
    v.addEventListener('ended', () => { again = setTimeout(() => { if (!v.seeking && v.ended) { v.currentTime = 0; set(true); } }, 700); });
    slider.addEventListener('input', () => to(slider.value / 1000));
    let held = false, last = 0;
    const at = e => {
      const b = disc.getBoundingClientRect();
      let a = Math.atan2(e.clientY - b.top - b.height / 2, e.clientX - b.left - b.width / 2) * 180 / Math.PI - 135;
      if (a < 0) a += 360;
      let q = a > 270 ? (a > 315 ? 0 : 1) : a / 270;
      if (Math.abs(q - last) > .6) q = last > .5 ? 1 : 0;   /* not across the gap at the bottom */
      last = q;
      to(q);
    };
    disc.addEventListener('pointerdown', e => { if (e.button) return; held = true; last = .5; disc.setPointerCapture(e.pointerId); at(e); });
    disc.addEventListener('pointermove', e => { if (held) at(e); });
    for (const x of ['pointerup', 'pointercancel']) disc.addEventListener(x, () => { held = false; });
    if (calm.matches) v.currentTime = END / 2;
  }

  /* Peek's three main screens share one GIF; the buttons move it behind the round window. */
  const strips = document.getElementById('film'), hold = document.getElementById('film-pause'),
    picks = [...strips.querySelectorAll('button')].filter(b => b !== hold), moving = strips.querySelector('img');
  hold.hidden = calm.matches;
  hold.addEventListener('click', () => {
    const on = hold.textContent === 'Pause';
    moving.src = `site/peek/peek${on ? '-still.webp' : '.gif'}`;
    hold.textContent = on ? 'Play' : 'Pause';
    hold.setAttribute('aria-label', on ? 'Play the moving picture' : 'Pause the moving picture');
  });
  picks.forEach((b, i) => b.addEventListener('click', () => {
    strips.style.setProperty('--at', i);
    picks.forEach(o => o.setAttribute('aria-pressed', String(o === b)));
  }));

  /* Album Roulette: the rim of the picture turns, the cover in the middle stays. */
  const wheel = document.getElementById('wheel'), ring = wheel.querySelector('.ring');
  let turns = 0;
  wheel.querySelector('.tap').hidden = calm.matches;
  wheel.querySelector('button').addEventListener('click', () => { ring.style.transform = `rotate(${turns += 1080}deg)`; });
  ring.addEventListener('transitionend', () => {
    wheel.querySelector('.tap span').textContent = 'This demo always stops on the same album.';
  });

  /* An answer that is linked to opens itself. */
  const openAnswer = () => {
    const d = location.hash.length > 1 && document.getElementById(location.hash.slice(1));
    if (d && d.tagName === 'DETAILS') { d.open = true; d.scrollIntoView(); }
  };
  addEventListener('hashchange', openAnswer);
  openAnswer();

  /* ---- The room: every fleck is one mirror's reflection on the wall behind the ball. ---- */
  let seed = 7;
  const rnd = () => (seed = (seed * 16807) % 2147483647) / 2147483647;
  const rays = [];
  for (let r = 0; r < 23; r++) {
    const lat = (r - 11) / 11.6 * PI / 2, n = Math.max(3, Math.round(40 * Math.cos(lat)));
    for (let i = 0; i < n; i++) if (rnd() < .8) rays.push({ y: Math.sin(lat) + rnd() * .03, c: Math.cos(lat), a: (i + rnd() * .3) / n * 2 * PI, s: .55 + rnd() * .6, l: .25 + rnd() * .75, k: Math.floor(rnd() * 6) });
  }
  const WHITE = ['255,255,255'];
  /* A fleck with a soft edge, drawn once for each colour. */
  const sprites = new Map();
  const sprite = colour => {
    if (!sprites.has(colour)) {
      const c = document.createElement('canvas');
      c.width = 96; c.height = 72;
      const x = c.getContext('2d');
      x.fillStyle = `rgba(${colour},.13)`;
      for (let i = 0; i < 10; i++) {
        const o = 2 + i * 1.7, r = 22 - i * 1.5;
        x.beginPath();
        if (x.roundRect) x.roundRect(o, o, 96 - 2 * o, 72 - 2 * o, r); else x.rect(o, o, 96 - 2 * o, 72 - 2 * o);
        x.fill();
      }
      sprites.set(colour, c);
    }
    return sprites.get(colour);
  };
  const makeRoom = (canvas, centre, text) => {
    const g = canvas.getContext('2d');
    let w = 0, h = 0, cx = 0, cy = 0, quiet = null;
    const size = () => {
      const d = Math.min(devicePixelRatio || 1, 1.5);
      w = canvas.clientWidth; h = canvas.clientHeight;
      canvas.width = w * d; canvas.height = h * d;
      g.setTransform(d, 0, 0, d, 0, 0);
      [cx, cy] = centre(w, h);
      const o = canvas.getBoundingClientRect(), t = text.getBoundingClientRect();
      quiet = [t.left - o.left - 10, t.top - o.top - 10, t.right - o.left + 10, t.bottom - o.top + 10];
    };
    new ResizeObserver(() => { size(); room.draw(room.angle, room.colours, room.power); }).observe(canvas);
    const room = {
      angle: .4, colours: WHITE, power: .5, seen: true,
      draw(angle, colours, power) {
        Object.assign(room, { angle, colours, power });
        g.clearRect(0, 0, w, h);
        g.globalCompositeOperation = 'lighter';
        const D = Math.max(w, h) * .3, fs = Math.max(5, Math.min(11, w / 110));
        for (const q of rays) {
          const a = q.a + angle, z = -Math.cos(a) * q.c;
          if (z > -.13) continue;
          const k = 1 / -z, x = cx + Math.sin(a) * q.c * k * D, y = cy - q.y * k * D;
          if (x < -60 || x > w + 60 || y < -60 || y > h + 60) continue;
          const f = Math.min(k, 5), len = fs * q.s * (.75 + f * .5), wid = fs * q.s * (.8 + f * .14);
          g.save();
          g.translate(x, y);
          g.rotate(Math.atan2(y - cy, x - cx));
          /* dimmer behind small text */
          const dim = x > quiet[0] && x < quiet[2] && y > quiet[1] && y < quiet[3] ? .3 : 1;
          g.globalAlpha = Math.min(1, dim * power * q.l * Math.min(1, 1.9 / f) * 1.25);
          g.drawImage(sprite(colours[q.k % colours.length]), -len * 1.3, -wid * 1.3, len * 2.6, wid * 2.6);
          g.restore();
        }
      }
    };
    new IntersectionObserver(([e]) => { room.seen = e.isIntersecting; if (room.seen) wake(); }).observe(canvas);
    size();
    return room;
  };

  /* ---- The ball: real facets on a sphere. The half that faces you carries one theme, the half
     behind it the next one. At rest the sphere is flat and the facets close to the exact screen. ---- */
  const ball = document.getElementById('ball');
  const still = ball.querySelector('img'), canvas = ball.querySelector('canvas');
  const name = document.getElementById('ball-name'), pause = document.getElementById('ball-pause');
  const pictures = new Map(), palettes = new Map();

  const load = i => {
    i = mod(i);
    if (!pictures.has(i)) pictures.set(i, new Promise((ok, no) => {
      const im = new Image();
      im.onload = () => {
        /* Six spots of the screen, brightened, are the colours of its light. */
        const c = document.createElement('canvas');
        c.width = c.height = 12;
        const x = c.getContext('2d', { willReadFrequently: true });
        x.drawImage(im, 0, 0, 12, 12);
        const px = x.getImageData(0, 0, 12, 12).data;
        const list = [];
        for (let y = 1; y < 11; y++) for (let k = 1; k < 11; k++) {
          const o = (y * 12 + k) * 4, v = [px[o], px[o + 1], px[o + 2]], hi = Math.max(...v);
          list.push({ v, hi, sat: hi - Math.min(...v) });
        }
        list.sort((p, q) => q.sat + q.hi * .5 - p.sat - p.hi * .5);
        palettes.set(i, [0, 9, 20, 33].map(k => list[k]).map(({ v, hi }) => v.map(n => Math.round(90 + 165 * n / Math.max(hi, 1))).join()).concat(WHITE, WHITE));
        ok(im);
      };
      im.onerror = no;
      im.src = `site/themes/${THEMES[i][0]}.webp`;
    }));
    return pictures.get(i);
  };

  const VS = `attribute vec3 p,m;attribute vec3 h;uniform float a,t;uniform mediump float b;varying vec2 uv;varying vec3 n;varying float r;
void main(){vec3 q=m+(p-m)*(1.-.13*b);uv=vec2(h.x>0.?q.x:-q.x,q.y)*.5+.5;r=h.y;
float c=cos(a),s=sin(a);mat3 Y=mat3(c,0.,-s,0.,1.,0.,s,0.,c);float d=cos(t),e=sin(t);mat3 X=mat3(1.,0.,0.,0.,d,e,0.,-e,d);
vec3 j=normalize(m+vec3(h.y-.5,h.z-.5,fract(h.y*7.)-.5)*.13);n=X*Y*j;vec3 w=X*Y*q;
gl_Position=vec4(w.xy,-w.z*.5,1.);if(h.x>0.)r+=2.;}`;
  const FS = `precision mediump float;uniform sampler2D f,g;uniform float b;varying vec2 uv;varying vec3 n;varying float r;
float box(vec3 v,vec3 c,float s){return smoothstep(s,s+.06,dot(v,normalize(c)));}
void main(){vec3 c=r>=2.?texture2D(f,uv).rgb:texture2D(g,uv).rgb;float k=fract(r);
vec3 v=reflect(vec3(0.,0.,-1.),normalize(n));
float l=box(v,vec3(-.7,.8,.5),.9)*1.5+box(v,vec3(.9,.35,.3),.93)+box(v,vec3(.1,-1.,.35),.95)*.5+box(v,vec3(-.9,-.3,-.2),.95)*.7;
float room=.05+.16*(v.y*.5+.5);float edge=pow(1.-max(n.z,0.),2.);
vec3 mir=c*(.42+.5*k)+vec3(room+l*(.5+.5*k)+edge*.12);
/* the inside of the far wall, seen through the gaps */
if(n.z<-.08)mir=vec3(.025);
gl_FragColor=vec4(mix(c,mir,b),1.);}`;

  const makeBall = () => {
    const gl = canvas.getContext('webgl', { antialias: true, alpha: true });
    if (!gl) return null;
    const pr = gl.createProgram();
    for (const [type, src] of [[gl.VERTEX_SHADER, VS], [gl.FRAGMENT_SHADER, FS]]) {
      const s = gl.createShader(type);
      gl.shaderSource(s, src);
      gl.compileShader(s);
      gl.attachShader(pr, s);
    }
    gl.linkProgram(pr);
    if (!gl.getProgramParameter(pr, gl.LINK_STATUS)) return null;
    gl.useProgram(pr);

    const data = [], ROWS = 26;
    const at = (lat, lon) => [Math.sin(lon) * Math.cos(lat), Math.sin(lat), Math.cos(lon) * Math.cos(lat)];
    for (let r = 0; r < ROWS; r++) {
      const a = (r / ROWS - .5) * PI, b = ((r + 1) / ROWS - .5) * PI, n = Math.max(2, Math.round(ROWS * Math.cos((a + b) / 2)));
      for (const side of [1, -1]) for (let i = 0; i < n; i++) {
        const o = side > 0 ? 0 : PI, l = (i / n - .5) * PI + o, k = ((i + 1) / n - .5) * PI + o;
        const q = [at(a, l), at(a, k), at(b, k), at(b, l)], mid = [0, 1, 2].map(x => (q[0][x] + q[1][x] + q[2][x] + q[3][x]) / 4), h = [side, rnd() * .98 + .01, rnd()];
        for (const v of [0, 1, 2, 0, 2, 3]) data.push(...q[v], ...mid, ...h);
      }
    }
    gl.bindBuffer(gl.ARRAY_BUFFER, gl.createBuffer());
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array(data), gl.STATIC_DRAW);
    ['p', 'm', 'h'].forEach((x, i) => {
      const l = gl.getAttribLocation(pr, x);
      gl.enableVertexAttribArray(l);
      gl.vertexAttribPointer(l, 3, gl.FLOAT, false, 36, i * 12);
    });
    const u = {};
    for (const x of ['a', 't', 'b', 'f', 'g']) u[x] = gl.getUniformLocation(pr, x);
    gl.uniform1i(u.f, 0);
    gl.uniform1i(u.g, 1);
    gl.enable(gl.DEPTH_TEST);
    gl.clearColor(0, 0, 0, 0);

    const textures = new Map();
    const texture = i => {
      if (!textures.has(i)) {
        const t = gl.createTexture();
        gl.activeTexture(gl.TEXTURE2);
        gl.bindTexture(gl.TEXTURE_2D, t);
        gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, true);
        gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGB, gl.RGB, gl.UNSIGNED_BYTE, loaded.get(i));
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
        textures.set(i, t);
      }
      return textures.get(i);
    };
    return {
      size() {
        const d = Math.min(devicePixelRatio || 1, 2), s = Math.round(canvas.clientWidth * d);
        if (canvas.width !== s) { canvas.width = canvas.height = s; gl.viewport(0, 0, s, s); }
      },
      /* angle in half turns; whole numbers are themes */
      draw(angle, b, front, back) {
        gl.activeTexture(gl.TEXTURE0 + 0); const f = texture(front), k = texture(back);
        gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, f);
        gl.activeTexture(gl.TEXTURE1); gl.bindTexture(gl.TEXTURE_2D, k);
        gl.uniform1f(u.a, angle * PI);
        gl.uniform1f(u.t, .16 * b);
        gl.uniform1f(u.b, b);
        gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
        gl.drawArrays(gl.TRIANGLES, 0, data.length / 9);
      }
    };
  };

  const loaded = new Map();
  const ready = i => load(i).then(im => loaded.set(mod(i), im));
  const [heroCanvas, endCanvas] = document.querySelectorAll('.room');
  const start = Math.floor(Math.random() * N);

  let pos = start, goal = start, speed = 0, from = start, t0 = 0, dur = 0, ballness = 0;
  let mode = 'rest', restAt = 0, held = false, auto = !calm.matches, gl = null, ticking = false, last = 0, drift = 0;

  const heroRoom = makeRoom(heroCanvas, () => {
    const a = heroCanvas.getBoundingClientRect(), b = ball.getBoundingClientRect();
    return [b.left - a.left + b.width / 2, b.top - a.top + b.height / 2];
  }, document.querySelector('.words'));
  const endRoom = makeRoom(endCanvas, (w, h) => [w / 2, h * -.05], document.querySelector('.foot'));

  const show = i => {
    i = mod(i);
    still.src = `site/themes/${THEMES[i][0]}.webp`;
    still.alt = `Now Playing in the ${THEMES[i][1]} theme`;
    name.textContent = THEMES[i][1];
  };
  const colours = () => palettes.get(mod(Math.round(pos))) || WHITE;
  /* The even half of the ball faces you at even positions. */
  const paint = () => {
    const lo = Math.floor(pos), hi = lo + 1;
    if (!loaded.has(mod(lo)) || !loaded.has(mod(hi))) return;
    const [front, back] = mod2(lo) ? [hi, lo] : [lo, hi];
    gl.draw(-pos, ballness, mod(front), mod(back));
  };
  const mod2 = n => ((n % 2) + 2) % 2;

  const settle = () => {
    pos = goal = Math.round(goal);
    mode = 'rest'; ballness = 0; speed = 0;
    ball.classList.remove('live');
    restAt = performance.now();
    ready(pos + 1); ready(pos - 1);
  };
  const go = (to, ms) => {
    if (!gl) { pos = goal = to; show(to); heroRoom.draw(drift, colours(), .4); ready(to).then(() => heroRoom.draw(drift, colours(), .4)); return; }
    const need = [];
    for (let i = Math.min(Math.floor(pos), to); i <= Math.max(Math.ceil(pos), to) + 1; i++) need.push(ready(i));
    Promise.all(need).then(() => {
      from = pos; goal = to; dur = ms; t0 = performance.now(); mode = 'turn';
      wake();
    }, () => {});
  };

  function tick(now) {
    /* Half the frames are enough while only the light drifts. */
    if (mode === 'rest' && now - last < 30) { requestAnimationFrame(tick); return; }
    const dt = Math.min(now - last, 50) / 1000;
    last = now;
    const before = pos;
    if (mode === 'turn') {
      const x = Math.min((now - t0) / dur, 1), e = x < .5 ? 4 * x * x * x : 1 - Math.pow(-2 * x + 2, 3) / 2;
      const ease = dur > 2500 ? 1 - Math.pow(1 - x, 3) : e;
      pos = from + (goal - from) * ease;
      ballness = Math.min(1, Math.max(ballness, Math.min(1, x * 5)), (1 - x) * 4);
      if (x >= 1) settle();
    } else if (mode === 'drag') {
      ballness = Math.min(1, ballness + dt * 6);
    }
    if (gl && mode !== 'rest') {
      gl.size();
      paint();
      if (Math.round(pos) !== Math.round(before) || mode === 'turn') { const i = mod(Math.round(pos)); if (still.dataset.i !== String(i)) { still.dataset.i = i; show(i); } }
      ball.classList.add('live');
    } else if (mode === 'rest' && auto && !held && !document.hidden && heroRoom.seen && !dialog.open && now - restAt > 4200) {
      restAt = Infinity;
      go(pos + 1, 1900);
    }
    /* The light turns with the ball, and never quite stops. */
    if (!calm.matches) drift += dt * .035;
    if (heroRoom.seen) heroRoom.draw(drift + pos * PI, colours(), .36 + .5 * ballness);
    if (endRoom.seen) endRoom.draw(drift * 2.4 + pos * .3, WHITE, .42);
    ticking = heroRoom.seen || endRoom.seen;
    if (ticking && (!calm.matches || mode !== 'rest')) requestAnimationFrame(tick); else ticking = false;
  }
  function wake() {
    if (ticking) return;
    ticking = true;
    last = performance.now();
    requestAnimationFrame(tick);
  }

  /* Hold it and spin it. */
  let x0 = 0, p0 = 0, lastX = 0, lastT = 0, moved = false;
  ball.addEventListener('pointerdown', e => {
    if (!gl || e.button) return;
    held = true; moved = false; x0 = lastX = e.clientX; lastT = e.timeStamp; p0 = pos; speed = 0;
    ball.setPointerCapture(e.pointerId);
  });
  ball.addEventListener('pointermove', e => {
    if (!held) return;
    const dx = e.clientX - x0;
    if (!moved && Math.abs(dx) < 6) return;
    moved = true;
    mode = 'drag';
    pos = p0 - dx / ball.clientWidth * 1.1;
    speed = .7 * speed + .3 * -(e.clientX - lastX) / ball.clientWidth * 1.1 / Math.max(e.timeStamp - lastT, 1) * 1000;
    lastX = e.clientX; lastT = e.timeStamp;
    ready(Math.floor(pos) - 1); ready(Math.floor(pos)); ready(Math.floor(pos) + 1); ready(Math.floor(pos) + 2);
    wake();
  });
  const drop = () => {
    if (!held) return;
    held = false;
    if (!moved) { if (mode === 'rest') go(Math.round(pos) + 1, 1700); return; }
    const far = Math.max(-5, Math.min(5, speed * .55));
    const to = Math.round(pos + far);
    go(to, 900 + 420 * Math.abs(to - pos));
  };
  ball.addEventListener('pointerup', drop);
  ball.addEventListener('pointercancel', drop);
  ball.addEventListener('dragstart', e => e.preventDefault());

  const setAuto = on => {
    auto = on;
    pause.setAttribute('aria-pressed', String(!on));
    pause.setAttribute('aria-label', on ? 'Stop turning' : 'Keep turning');
    name.setAttribute('aria-live', on ? 'off' : 'polite');
    restAt = performance.now() - 3000;
    wake();
  };
  pause.addEventListener('click', () => setAuto(!auto));
  document.querySelectorAll('[data-turn]').forEach(b => b.addEventListener('click', () => {
    if (auto) setAuto(false);
    go(Math.round(goal) + Number(b.dataset.turn), 1500);
  }));

  /* The first spin, slowing down to a theme picked at random. */
  show(start);
  document.querySelector('.controls').hidden = false;
  if (calm.matches) { pause.hidden = true; ready(start).then(() => heroRoom.draw(.4, colours(), .4)); endRoom.draw(.9, WHITE, .42); }
  else {
    gl = makeBall();
    canvas.addEventListener('webglcontextlost', () => { gl = null; settle(); });
    if (gl) { pos = start - 3; restAt = Infinity; ballness = 1; gl.size(); go(start, 4200); }
    wake();
  }
}
