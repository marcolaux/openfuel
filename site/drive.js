/* The front page as a drive: which footage is behind the page, the compass tape, the road map and the dial. Without this file the page still reads from top to bottom. */
(function () {
  'use strict';
  var calm = window.matchMedia('(prefers-reduced-motion: reduce)').matches;
  var $ = function (s) { return document.querySelector(s); };
  var all = function (s) { return Array.prototype.slice.call(document.querySelectorAll(s)); };

  // Pages menu on phones
  var toggle = $('.bar-toggle'), pages = $('.bar-pages');
  function menu(open) { pages.classList.toggle('is-open', open); toggle.setAttribute('aria-expanded', String(open)); }
  toggle.addEventListener('click', function () { menu(!pages.classList.contains('is-open')); });
  document.addEventListener('keydown', function (e) { if (e.key === 'Escape') menu(false); });

  // Footage: only the scene in view plays
  var scenes = {}, shown = null, trailer = $('[data-trailer] video');
  function busy() { return calm || document.hidden || (trailer && !trailer.paused && !trailer.ended); }
  var again = 0;
  function roll() { // Safari turns the first call down while the page is still loading: a few more tries, and one at the first touch
    var s = scenes[shown]; if (!s || busy()) return;
    var p = s.film.play();
    if (p && p.then) p.then(function () { again = 0; if (busy()) s.film.pause(); }, function () { if (again++ < 8) setTimeout(roll, 400); });
  }
  addEventListener('load', roll);
  addEventListener('touchstart', roll, { once: true, passive: true });
  all('.scene').forEach(function (s) { scenes[s.dataset.name] = { box: s, film: s.querySelector('video') }; });
  function show(name) {
    if (name === shown || !scenes[name]) return;
    var old = scenes[shown]; shown = name;
    scenes[name].box.classList.add('is-on');
    roll();
    if (old) { old.box.classList.remove('is-on'); setTimeout(function () { if (scenes[shown] !== old) old.film.pause(); }, 1100); }
  }

  // The trailer and the footage take turns; out of view the trailer pauses
  if (trailer) {
    trailer.addEventListener('play', function () { for (var n in scenes) scenes[n].film.pause(); });
    trailer.addEventListener('pause', roll);
    trailer.addEventListener('ended', roll);
    if ('IntersectionObserver' in window) {
      var seen = false;
      new IntersectionObserver(function (e) {
        var now = e[e.length - 1].intersectionRatio >= 0.35;
        if (seen && !now && !trailer.paused && !document.fullscreenElement && !trailer.webkitDisplayingFullscreen) trailer.pause();
        seen = now;
      }, { threshold: [0, 0.35] }).observe(trailer);
    }
  }

  // Compass tape
  var marks = all('[data-mark]'), strip = $('.tape-strip'), PER = 190;
  strip.style.width = (marks.length + 5) * PER + 'px'; strip.style.marginLeft = -3 * PER + 'px';
  var links = marks.map(function (m, i) {
    var a = document.createElement('a'); a.href = '#' + m.id; a.textContent = m.dataset.mark; a.style.left = (i + 3) * PER + 'px'; strip.appendChild(a); return a;
  });

  // Dial, 0 to 8, over 220 degrees
  var NS = 'http://www.w3.org/2000/svg', ticks = $('.d-ticks'), needle = $('.d-needle'), dial = $('.hud-dial'), kmh = $('.d-speed b'), odo = $('.d-odo');
  var CX = 100, CY = 100, ang = function (r) { return -200 + r * 27.5; };
  function pt(a, r) { a = a * Math.PI / 180; return (CX + r * Math.cos(a)).toFixed(1) + ' ' + (CY + r * Math.sin(a)).toFixed(1); }
  function el(n, at, txt) { var e = document.createElementNS(NS, n); for (var k in at) e.setAttribute(k, at[k]); if (txt) e.textContent = txt; ticks.appendChild(e); }
  el('path', { d: 'M' + pt(ang(0), 92) + 'A92 92 0 1 1 ' + pt(ang(8), 92) });
  el('path', { d: 'M' + pt(ang(6), 88) + 'A88 88 0 0 1 ' + pt(ang(8), 88), 'class': 'red' });
  for (var i = 0; i <= 16; i++) el('path', { d: 'M' + pt(ang(i / 2), 92) + 'L' + pt(ang(i / 2), i % 2 ? 86 : 80) });
  for (i = 0; i <= 8; i++) { var q = pt(ang(i), 69).split(' '); el('text', { x: q[0], y: q[1] }, String(i)); }

  var road = $('.r-main'), me = $('.r-me'), len = road.getTotalLength();
  var tops = [], max = 1, lastY = scrollY, lastT = 0, v = 0, rev = 0.8, driven = 0, running = false;
  function measure() { tops = marks.map(function (m) { return m.getBoundingClientRect().top + scrollY; }); max = Math.max(1, document.documentElement.scrollHeight - innerHeight); }
  function place() {
    var y = scrollY, mid = y + innerHeight * 0.5, at = 0;
    for (var i = 0; i < tops.length; i++) if (tops[i] <= mid) at = i;
    var next = at + 1 < tops.length ? tops[at + 1] : document.documentElement.scrollHeight;
    var pos = at + Math.min(1, (mid - tops[at]) / (next - tops[at]));
    if (y < 4) pos = 0;
    strip.style.transform = 'translateX(' + (-pos * PER).toFixed(1) + 'px)';
    links.forEach(function (a, i) { a.classList.toggle('is-here', i === at); });
    show(marks[at].dataset.scene);
    document.body.classList.toggle('is-open-road', marks[at].classList.contains('leg'));
    var s = Math.min(1, y / max) * len, a = road.getPointAtLength(s), b = road.getPointAtLength(Math.min(len, s + 2)), c = road.getPointAtLength(Math.max(0, s - 2));
    me.setAttribute('transform', 'translate(' + a.x + ' ' + a.y + ') rotate(' + (Math.atan2(b.y - c.y, b.x - c.x) * 180 / Math.PI + 90) + ')');
  }
  function digits() { var s = ('00000000' + Math.floor(driven / 10)).slice(-8); odo.innerHTML = s.slice(0, 7) + '<i>' + s.slice(7) + '</i>'; }
  function tick(t) {
    var dt = Math.min(64, t - lastT || 16), dy = Math.abs(scrollY - lastY); lastT = t; lastY = scrollY; driven += dy;
    v += (Math.min(236, dy / dt * 48) - v) * (1 - Math.exp(-dt / (dy ? 130 : 240)));
    var gear = Math.min(5, Math.floor(v / 42)), want = v < 1 ? 0.8 : (gear ? 3.2 : 0.8) + (v - gear * 42) / 42 * (gear ? 3.6 : 6);
    rev += (Math.min(7.8, want) - rev) * (1 - Math.exp(-dt / 70));
    if (!calm) { needle.setAttribute('transform', 'translate(100 100) rotate(' + (ang(rev) + 90).toFixed(1) + ')'); kmh.textContent = Math.round(v); digits(); dial.classList.toggle('is-live', v > 2); }
    place();
    if (dy || v > 0.4) requestAnimationFrame(tick); else { running = false; kmh.textContent = 0; dial.classList.remove('is-live'); }
  }
  function go() { if (!running) { running = true; lastT = performance.now(); requestAnimationFrame(tick); } }
  addEventListener('scroll', go, { passive: true });
  addEventListener('resize', function () { measure(); place(); });
  addEventListener('load', function () { measure(); place(); });
  document.addEventListener('visibilitychange', function () { if (document.hidden && scenes[shown]) scenes[shown].film.pause(); else roll(); });
  document.addEventListener('toggle', function () { measure(); }, true);
  needle.setAttribute('transform', 'translate(100 100) rotate(' + (ang(0.8) + 90) + ')'); digits(); measure(); place();
})();
