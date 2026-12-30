/* OpenFUEL website progressive enhancements: scheme toggle, scene switcher, history filter, copy buttons, lightbox, TOC spy, scroll-reveal */
(function () {
  'use strict';

  // 1. Light / dark scheme toggle (respects system default until clicked)
  var schemeBtn = document.querySelector('[data-scheme-toggle]');
  var root = document.documentElement;
  try {
    var saved = localStorage.getItem('openfuel-scheme');
    if (saved === 'dark' || saved === 'light') {
      root.setAttribute('data-scheme', saved);
    }
  } catch (e) {}

  function currentScheme() {
    var explicit = root.getAttribute('data-scheme');
    if (explicit === 'dark' || explicit === 'light') return explicit;
    return window.matchMedia && window.matchMedia('(prefers-color-scheme: light)').matches ? 'light' : 'dark';
  }

  function syncSchemeLabel() {
    if (!schemeBtn) return;
    var mode = currentScheme();
    schemeBtn.textContent = mode === 'dark' ? 'Light' : 'Dark';
    schemeBtn.setAttribute('aria-label', 'Switch to ' + (mode === 'dark' ? 'light' : 'dark') + ' theme');
  }

  if (schemeBtn) {
    syncSchemeLabel();
    schemeBtn.addEventListener('click', function () {
      var next = currentScheme() === 'dark' ? 'light' : 'dark';
      root.setAttribute('data-scheme', next);
      try { localStorage.setItem('openfuel-scheme', next); } catch (e) {}
      syncSchemeLabel();
    });
  }

  // 2. Mobile nav toggle (closes on link click, outside click, Escape, or desktop resize)
  var navBtn = document.querySelector('[data-nav-toggle]');
  var nav = document.querySelector('[data-site-nav]');
  if (navBtn && nav) {
    function setNavOpen(open) {
      nav.classList.toggle('is-open', open);
      navBtn.setAttribute('aria-expanded', open ? 'true' : 'false');
    }

    navBtn.addEventListener('click', function () {
      setNavOpen(!nav.classList.contains('is-open'));
    });

    nav.querySelectorAll('a').forEach(function (link) {
      link.addEventListener('click', function () {
        if (nav.classList.contains('is-open')) setNavOpen(false);
      });
    });

    document.addEventListener('click', function (e) {
      if (!nav.classList.contains('is-open')) return;
      if (nav.contains(e.target) || navBtn.contains(e.target)) return;
      setNavOpen(false);
    });

    document.addEventListener('keydown', function (e) {
      if (e.key === 'Escape' && nav.classList.contains('is-open')) {
        setNavOpen(false);
        navBtn.focus();
      }
    });

    if (window.matchMedia) {
      var desktopQuery = window.matchMedia('(min-width: 48.01rem)');
      var onMediaChange = function (ev) {
        if (ev.matches && nav.classList.contains('is-open')) setNavOpen(false);
      };
      if (desktopQuery.addEventListener) {
        desktopQuery.addEventListener('change', onMediaChange);
      } else if (desktopQuery.addListener) {
        desktopQuery.addListener(onMediaChange);
      }
    }
  }

  var reducedMotion = window.matchMedia && window.matchMedia('(prefers-reduced-motion: reduce)').matches;
  function revealPill(el) {
    if (!el || typeof el.scrollIntoView !== 'function') return;
    var parent = el.parentElement;
    if (!parent || parent.scrollWidth <= parent.clientWidth + 1) return;
    el.scrollIntoView({ behavior: reducedMotion ? 'auto' : 'smooth', block: 'nearest', inline: 'nearest' });
  }

  var suppressNextLightboxClick = false;

  // 3. Hero screenshot slider ([data-hero-slider]: swipe, arrows, dots, auto-advance)
  document.querySelectorAll('[data-hero-slider]').forEach(function (slider) {
    var track = slider.querySelector('[data-slider-track]');
    var slides = Array.prototype.slice.call(slider.querySelectorAll('[data-slide]'));
    var prevBtn = slider.querySelector('[data-slider-prev]');
    var nextBtn = slider.querySelector('[data-slider-next]');
    var captionEl = slider.querySelector('[data-slider-caption]');
    var dotsHost = slider.querySelector('[data-slider-dots]');
    if (!track || slides.length < 2) return;

    var index = 0;
    var timer = 0;
    var paused = false;
    var INTERVAL_MS = 5600;
    var dots = [];

    if (dotsHost) {
      slides.forEach(function (_, i) {
        var dot = document.createElement('button');
        dot.type = 'button';
        dot.className = 'slider-dot' + (i === 0 ? ' is-active' : '');
        dot.setAttribute('role', 'tab');
        dot.setAttribute('aria-selected', i === 0 ? 'true' : 'false');
        dot.setAttribute('aria-label', 'Screenshot ' + (i + 1) + ' of ' + slides.length);
        dot.innerHTML = '<span class="slider-dot-fill"></span>';
        dot.addEventListener('click', function () {
          goTo(i, true);
        });
        dotsHost.appendChild(dot);
        dots.push(dot);
      });
    }

    function restartAuto() {
      if (timer) window.clearTimeout(timer);
      timer = 0;
      if (reducedMotion || paused || document.hidden) {
        slider.classList.add('is-paused');
        return;
      }
      slider.classList.remove('is-paused');
      timer = window.setTimeout(function () {
        goTo(index + 1, false);
      }, INTERVAL_MS);
    }

    function goTo(next, manual) {
      index = (next + slides.length) % slides.length;
      track.style.transform = 'translate3d(' + (-index * 100) + '%, 0, 0)';
      slides.forEach(function (sl, i) {
        sl.classList.toggle('is-active', i === index);
      });
      dots.forEach(function (d, i) {
        var active = i === index;
        d.classList.toggle('is-active', active);
        d.setAttribute('aria-selected', active ? 'true' : 'false');
        if (active) {
          var fill = d.querySelector('.slider-dot-fill');
          if (fill) {
            fill.style.animation = 'none';
            void fill.offsetWidth;
            fill.style.animation = '';
          }
        }
      });
      if (captionEl) {
        captionEl.textContent = slides[index].getAttribute('data-caption') || '';
      }
      if (manual) restartAuto();
      else restartAuto();
    }

    if (prevBtn) prevBtn.addEventListener('click', function () { goTo(index - 1, true); });
    if (nextBtn) nextBtn.addEventListener('click', function () { goTo(index + 1, true); });

    slider.addEventListener('mouseenter', function () { paused = true; restartAuto(); });
    slider.addEventListener('mouseleave', function () { paused = false; restartAuto(); });
    slider.addEventListener('focusin', function () { paused = true; restartAuto(); });
    slider.addEventListener('focusout', function (e) {
      if (!slider.contains(e.relatedTarget)) {
        paused = false;
        restartAuto();
      }
    });
    document.addEventListener('visibilitychange', restartAuto);

    slider.setAttribute('tabindex', '0');
    slider.addEventListener('keydown', function (e) {
      if (e.key === 'ArrowLeft') { e.preventDefault(); goTo(index - 1, true); }
      if (e.key === 'ArrowRight') { e.preventDefault(); goTo(index + 1, true); }
    });

    // Touch / pointer swipe support on viewport
    var viewport = slider.querySelector('.hero-slider-viewport') || track;
    var startX = 0;
    var startY = 0;
    var deltaX = 0;
    var dragging = false;
    var lockedHoriz = null;

    viewport.addEventListener('pointerdown', function (e) {
      if (e.target && e.target.closest && e.target.closest('button')) return;
      if (e.pointerType === 'mouse' && e.button !== 0) return;
      dragging = true;
      lockedHoriz = null;
      startX = e.clientX;
      startY = e.clientY;
      deltaX = 0;
      paused = true;
      restartAuto();
      track.classList.add('is-dragging');
    });

    window.addEventListener('pointermove', function (e) {
      if (!dragging) return;
      var dx = e.clientX - startX;
      var dy = e.clientY - startY;
      if (lockedHoriz === null && (Math.abs(dx) > 8 || Math.abs(dy) > 8)) {
        lockedHoriz = Math.abs(dx) > Math.abs(dy);
      }
      if (!lockedHoriz) return;
      deltaX = dx;
      var w = Math.max(viewport.clientWidth, 1);
      var pct = (-index * 100) + (deltaX / w) * 100;
      track.style.transform = 'translate3d(' + pct + '%, 0, 0)';
    }, { passive: true });

    function finishDrag() {
      if (!dragging) return;
      dragging = false;
      track.classList.remove('is-dragging');
      var w = Math.max(viewport.clientWidth, 1);
      if (lockedHoriz && Math.abs(deltaX) > 12) {
        suppressNextLightboxClick = true;
        window.setTimeout(function () { suppressNextLightboxClick = false; }, 80);
      }
      if (lockedHoriz && Math.abs(deltaX) > Math.min(64, w * 0.14)) {
        goTo(deltaX < 0 ? index + 1 : index - 1, true);
      } else {
        goTo(index, true);
      }
      paused = false;
      restartAuto();
    }

    window.addEventListener('pointerup', finishDrag);
    window.addEventListener('pointercancel', finishDrag);

    restartAuto();
  });

  // 3a. Release trailer: one button on the poster, the browser's own controls once it plays; links to #trailer start it too
  document.querySelectorAll('[data-trailer]').forEach(function (frame) {
    var video = frame.querySelector('video');
    var button = frame.querySelector('[data-trailer-play]');
    if (!video || !button || !video.play) return;

    video.controls = false;
    button.hidden = false;

    function start() {
      button.hidden = true;
      video.controls = true;
      frame.scrollIntoView({ behavior: reducedMotion ? 'auto' : 'smooth', block: 'center' });
      var started = video.play();
      if (started && started.catch) started.catch(function () { /* the controls are there to try again */ });
    }

    button.addEventListener('click', function () {
      start();
      video.focus({ preventScroll: true });
    });
    video.addEventListener('click', function () {
      if (!button.hidden) start();
    });
    if (frame.closest('#trailer')) {
      document.querySelectorAll('a[href="#trailer"]').forEach(function (link) {
        link.addEventListener('click', function (e) {
          e.preventDefault();
          start();
        });
      });
    }
  });

  // 3b. Stage scene switchers (tabs + thumbnail filmstrip synced together, with ArrowLeft / ArrowRight navigation)
  var switchers = document.querySelectorAll('[data-scene-group]');
  switchers.forEach(function (group) {
    var controls = Array.prototype.slice.call(group.querySelectorAll('[data-scene]:not(.scene-pane)'));
    var panes = Array.prototype.slice.call(group.querySelectorAll('.scene-pane[data-scene]'));

    function activateScene(target, focusActiveTab) {
      if (!target) return;
      controls.forEach(function (c) {
        var on = c.getAttribute('data-scene') === target;
        c.classList.toggle('is-active', on);
        if (c.getAttribute('role') === 'tab' || c.hasAttribute('aria-selected')) {
          c.setAttribute('aria-selected', on ? 'true' : 'false');
        }
        if (c.getAttribute('role') === 'tab') {
          c.setAttribute('tabindex', on ? '0' : '-1');
          if (on && focusActiveTab) c.focus();
        }
        if (on) revealPill(c);
      });
      panes.forEach(function (p) {
        p.hidden = p.getAttribute('data-scene') !== target;
      });
    }

    controls.forEach(function (ctrl) {
      if (ctrl.getAttribute('role') === 'tab') {
        var isCurrent = ctrl.classList.contains('is-active') || ctrl.getAttribute('aria-selected') === 'true';
        ctrl.setAttribute('tabindex', isCurrent ? '0' : '-1');
      }
      ctrl.addEventListener('click', function () {
        activateScene(ctrl.getAttribute('data-scene'), false);
      });
    });

    var tablists = Array.prototype.slice.call(group.querySelectorAll('[role="tablist"]'));
    tablists.forEach(function (tablist) {
      tablist.addEventListener('keydown', function (e) {
        if (e.key !== 'ArrowLeft' && e.key !== 'ArrowRight' && e.key !== 'Home' && e.key !== 'End') return;
        var tabs = Array.prototype.slice.call(tablist.querySelectorAll('[role="tab"][data-scene]'));
        if (!tabs.length) return;
        var idx = tabs.indexOf(document.activeElement);
        if (idx < 0) {
          for (var i = 0; i < tabs.length; i++) {
            if (tabs[i].classList.contains('is-active') || tabs[i].getAttribute('aria-selected') === 'true') {
              idx = i;
              break;
            }
          }
          if (idx < 0) idx = 0;
        }
        var nextIdx = idx;
        if (e.key === 'ArrowRight') nextIdx = (idx + 1) % tabs.length;
        else if (e.key === 'ArrowLeft') nextIdx = (idx - 1 + tabs.length) % tabs.length;
        else if (e.key === 'Home') nextIdx = 0;
        else if (e.key === 'End') nextIdx = tabs.length - 1;
        e.preventDefault();
        activateScene(tabs[nextIdx].getAttribute('data-scene'), true);
      });
    });
  });

  // 4. Copy buttons on <pre data-copy>
  document.querySelectorAll('pre[data-copy]').forEach(function (pre) {
    var btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'copy-btn';
    btn.textContent = 'Copy';
    btn.addEventListener('click', function () {
      var code = pre.querySelector('code');
      var text = (code ? code.textContent : pre.textContent).trim();
      if (!navigator.clipboard) return;
      navigator.clipboard.writeText(text).then(function () {
        btn.textContent = 'Copied';
        btn.classList.add('is-copied');
        window.setTimeout(function () {
          btn.textContent = 'Copy';
          btn.classList.remove('is-copied');
        }, 1600);
      });
    });
    pre.appendChild(btn);
  });

  // 5. History category filter chips
  var filterChips = Array.prototype.slice.call(document.querySelectorAll('.filter-chip[data-filter]'));
  var entries = Array.prototype.slice.call(document.querySelectorAll('.log-entry[data-category]'));
  function applyFilter(category) {
    filterChips.forEach(function (chip) {
      var active = chip.getAttribute('data-filter') === category;
      chip.classList.toggle('is-active', active);
      chip.setAttribute('aria-pressed', active ? 'true' : 'false');
    });
    entries.forEach(function (entry) {
      entry.hidden = category !== 'all' && entry.getAttribute('data-category') !== category;
    });
  }
  if (filterChips.length && entries.length) {
    filterChips.forEach(function (chip) {
      chip.addEventListener('click', function () {
        applyFilter(chip.getAttribute('data-filter') || 'all');
        revealPill(chip);
      });
    });
    window.addEventListener('hashchange', function () {
      var id = window.location.hash.slice(1);
      var target = id ? document.getElementById(id) : null;
      if (target && target.hidden) applyFilter('all');
    });
  }

  // 6. Screenshot lightbox (checks figcaption, then .tele-desc or .stage-meta, then alt)
  var shots = Array.prototype.slice.call(document.querySelectorAll('img[data-lightbox]'));
  if (shots.length) {
    var modal = document.createElement('div');
    modal.className = 'lightbox';
    modal.hidden = true;
    modal.setAttribute('role', 'dialog');
    modal.setAttribute('aria-modal', 'true');
    modal.setAttribute('aria-label', 'Screenshot viewer');
    modal.innerHTML =
      '<div class="lightbox-inner">' +
        '<img src="" alt="">' +
        '<div class="lightbox-bar">' +
          '<div class="lightbox-caption"></div>' +
          '<div class="lightbox-controls">' +
            '<button type="button" class="lightbox-btn" data-lb-prev aria-label="Previous">&larr;</button>' +
            '<button type="button" class="lightbox-btn" data-lb-next aria-label="Next">&rarr;</button>' +
            '<button type="button" class="lightbox-btn" data-lb-close>Close</button>' +
          '</div>' +
        '</div>' +
      '</div>';
    document.body.appendChild(modal);

    var modalImg = modal.querySelector('img');
    var modalCap = modal.querySelector('.lightbox-caption');
    var currentIdx = 0;

    function formatCaptionElement(el) {
      if (!el) return '';
      if (el.classList && el.classList.contains('stage-meta') && el.children.length > 1) {
        var parts = [];
        for (var i = 0; i < el.children.length; i++) {
          var part = el.children[i].textContent.replace(/\s+/g, ' ').trim();
          if (part) parts.push(part);
        }
        if (parts.length) return parts.join(' \u00b7 ');
      }
      return el.textContent.replace(/\s+/g, ' ').trim();
    }

    function lookupShotCaption(img) {
      var slide = img.closest ? img.closest('[data-slide]') : null;
      if (slide && slide.getAttribute('data-caption')) {
        return slide.getAttribute('data-caption');
      }
      var fig = img.closest ? img.closest('figure') : null;
      var cap = fig ? fig.querySelector('figcaption') : null;
      if (!cap && img.closest) {
        var pane = img.closest('.scene-pane');
        if (pane) cap = pane.querySelector('.shot-line, .tele-desc, .stage-meta');
      }
      if (!cap && img.closest) {
        var well = img.closest('.stage-well');
        if (well) {
          cap = well.querySelector('.scene-pane:not([hidden]) .shot-line, .shot-line, .tele-desc, .stage-meta');
        }
      }
      if (!cap && img.closest) {
        var group = img.closest('[data-scene-group]');
        if (group) {
          cap = group.querySelector('.scene-pane:not([hidden]) .tele-desc, .tele-desc, .stage-meta');
        }
      }
      var text = formatCaptionElement(cap);
      return text || img.getAttribute('alt') || '';
    }

    function showShot(index) {
      currentIdx = (index + shots.length) % shots.length;
      var img = shots[currentIdx];
      modalImg.src = img.getAttribute('src');
      modalImg.alt = img.getAttribute('alt') || '';
      modalCap.textContent = lookupShotCaption(img);
      modal.hidden = false;
    }

    function closeModal() {
      modal.hidden = true;
      modalImg.removeAttribute('src');
    }

    shots.forEach(function (img, idx) {
      img.addEventListener('click', function (e) {
        if (suppressNextLightboxClick) {
          e.preventDefault();
          suppressNextLightboxClick = false;
          return;
        }
        showShot(idx);
      });
    });
    modal.querySelector('[data-lb-prev]').addEventListener('click', function () { showShot(currentIdx - 1); });
    modal.querySelector('[data-lb-next]').addEventListener('click', function () { showShot(currentIdx + 1); });
    modal.querySelector('[data-lb-close]').addEventListener('click', closeModal);
    modal.addEventListener('click', function (e) { if (e.target === modal) closeModal(); });
    document.addEventListener('keydown', function (e) {
      if (modal.hidden) return;
      if (e.key === 'Escape') closeModal();
      if (e.key === 'ArrowLeft') showShot(currentIdx - 1);
      if (e.key === 'ArrowRight') showShot(currentIdx + 1);
    });
  }

  // 7. Sticky TOC scroll-spy
  var tocLinks = Array.prototype.slice.call(document.querySelectorAll('.toc-nav a[href^="#"]'));
  if (tocLinks.length && 'IntersectionObserver' in window) {
    var map = {};
    var targets = [];
    tocLinks.forEach(function (link) {
      var id = link.getAttribute('href').slice(1);
      var sec = document.getElementById(id);
      if (sec) { map[id] = link; targets.push(sec); }
    });
    var observer = new IntersectionObserver(
      function (records) {
        records.forEach(function (rec) {
          if (rec.isIntersecting && map[rec.target.id]) {
            tocLinks.forEach(function (l) { l.classList.remove('is-active'); });
            map[rec.target.id].classList.add('is-active');
          }
        });
      },
      { rootMargin: '-15% 0px -72% 0px', threshold: 0 }
    );
    targets.forEach(function (sec) { observer.observe(sec); });
  }

  // 8. Open parent <details class="tech-details"> when navigating to a hash inside it
  function openTargetDetails() {
    var id = window.location.hash.slice(1);
    if (!id) return;
    var target = document.getElementById(id);
    if (!target) return;
    var drawer = target.closest ? target.closest('details.tech-details') : null;
    if (drawer && !drawer.open) drawer.open = true;
  }
  openTargetDetails();
  window.addEventListener('hashchange', openTargetDetails);

  // 9. Progressive scroll-reveal ([data-reveal])
  var revealEls = Array.prototype.slice.call(document.querySelectorAll('[data-reveal]'));
  if (revealEls.length && !reducedMotion && 'IntersectionObserver' in window) {
    var viewH = window.innerHeight || root.clientHeight || 0;
    var initialCutoff = viewH * 0.94;
    var pendingReveal = [];

    revealEls.forEach(function (el) {
      var rect = el.getBoundingClientRect();
      if (rect.top <= initialCutoff) {
        el.classList.add('is-visible');
      } else {
        pendingReveal.push(el);
      }
    });

    root.classList.add('has-reveal');

    if (pendingReveal.length) {
      var revealObserver = new IntersectionObserver(
        function (records) {
          records.forEach(function (rec) {
            if (
              (rec.isIntersecting && (rec.intersectionRatio >= 0.05 || rec.intersectionRect.height >= 48)) ||
              rec.boundingClientRect.top < 0
            ) {
              rec.target.classList.add('is-visible');
              revealObserver.unobserve(rec.target);
            }
          });
        },
        { rootMargin: '0px 0px -6% 0px', threshold: [0, 0.05] }
      );
      pendingReveal.forEach(function (el) {
        revealObserver.observe(el);
      });
    }
  }
})();
