/*
 * OpenFUEL — Self-contained, zero-dependency two-pass WebGL FUEL sky & atmosphere.
 * Served 100% locally with zero external network requests.
 *
 * Pass 1: Full-screen volumetric light-marched FUEL sky shader
 *   - 4 scroll-driven atmospheric zones inspired by Asobo Studio's 2009 FUEL:
 *       0.00  High-Desert Golden Sun & Dust Veil
 *       0.34  Burnt Forest Wildfire Dusk
 *       0.67  Drownington Tornado & Storm Front (distant mist-veiled funnel + sheet lightning)
 *       1.00  Starry Desert Night & Campfire Horizon (Milky Way band + dual optical star layers)
 *   - 2 perspective-tilted curl-warped Simplex FBM cloud decks (high cirrus + mid cumulonimbus)
 *   - 4-step directional light march toward sunPos with Beer-Lambert transmittance,
 *     powder/silver-lining scattering, Henyey-Greenstein phase, and crepuscular god-rays
 *   - Low-altitude blowing desert dust / horizon mist veil + native Light Mode + ACES filmic curve
 *
 * Pass 2: 3D perspective-parallax atmospheric bokeh particles (gl.POINTS)
 *   - ~140 volumetric motes/embers/mist/sparks wrapped toroidally around scroll & wind drift
 *   - Purely decorative: zero UI controls, sliders, clocks, or settings.
 */
(function () {
  'use strict';

  function clamp(v, lo, hi) {
    return v < lo ? lo : v > hi ? hi : v;
  }

  function lerp(a, b, t) {
    return a + (b - a) * t;
  }

  function smoothstepJS(edge0, edge1, x) {
    var t = clamp((x - edge0) / (edge1 - edge0), 0, 1);
    return t * t * (3 - 2 * t);
  }

  function isLightScheme() {
    var explicit = document.documentElement.getAttribute('data-scheme');
    if (explicit === 'light') return true;
    if (explicit === 'dark') return false;
    return Boolean(window.matchMedia && window.matchMedia('(prefers-color-scheme: light)').matches);
  }

  function evalWindVelocity(s) {
    var w1 = smoothstepJS(0.0, 0.34, s);
    var w2 = smoothstepJS(0.34, 0.67, s);
    var w3 = smoothstepJS(0.67, 1.0, s);

    var vx = lerp(-0.34, -0.22, w1);
    vx = lerp(vx, 1.05, w2);
    vx = lerp(vx, -0.16, w3);

    var vy = lerp(0.07, 0.52, w1);
    vy = lerp(vy, -0.32, w2);
    vy = lerp(vy, 0.22, w3);

    return { vx: vx, vy: vy };
  }

  function makePerspective(out, fovDeg, aspect, near, far) {
    var f = 1.0 / Math.tan((fovDeg * Math.PI) / 360.0);
    var nf = 1.0 / (near - far);
    for (var i = 0; i < 16; i++) out[i] = 0;
    out[0] = f / Math.max(aspect, 0.0001);
    out[5] = f;
    out[10] = (far + near) * nf;
    out[11] = -1.0;
    out[14] = 2.0 * far * near * nf;
    return out;
  }

  function compileShader(gl, type, source) {
    var sh = gl.createShader(type);
    if (!sh) return null;
    gl.shaderSource(sh, source);
    gl.compileShader(sh);
    if (!gl.getShaderParameter(sh, gl.COMPILE_STATUS)) {
      gl.deleteShader(sh);
      return null;
    }
    return sh;
  }

  function createProgram(gl, vsSource, fsSource) {
    var vs = compileShader(gl, gl.VERTEX_SHADER, vsSource);
    var fs = compileShader(gl, gl.FRAGMENT_SHADER, fsSource);
    if (!vs || !fs) {
      if (vs) gl.deleteShader(vs);
      if (fs) gl.deleteShader(fs);
      return null;
    }
    var prog = gl.createProgram();
    if (!prog) return null;
    gl.attachShader(prog, vs);
    gl.attachShader(prog, fs);
    gl.linkProgram(prog);
    gl.deleteShader(vs);
    gl.deleteShader(fs);
    if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) {
      gl.deleteProgram(prog);
      return null;
    }
    return prog;
  }

  var SKY_VS = `
    attribute vec2 aPos;
    varying vec2 vUv;
    void main() {
      vUv = aPos * 0.5 + 0.5;
      gl_Position = vec4(aPos, 0.0, 1.0);
    }
  `;

  var SKY_FS = `
    precision highp float;

    uniform vec2  uRes;
    uniform float uTime;
    uniform float uScroll;
    uniform float uLightMode;
    uniform float uMotion;

    varying vec2 vUv;

    // Ashima 2D Simplex Noise — isotropic, grid-artifact-free
    vec3 mod289(vec3 x) { return x - floor(x * (1.0 / 289.0)) * 289.0; }
    vec2 mod289(vec2 x) { return x - floor(x * (1.0 / 289.0)) * 289.0; }
    vec3 permute(vec3 x) { return mod289(((x * 34.0) + 1.0) * x); }

    float snoise(vec2 v) {
      const vec4 C = vec4(
         0.211324865405187,
         0.366025403784439,
        -0.577350269189626,
         0.024390243902439
      );
      vec2 i  = floor(v + dot(v, C.yy));
      vec2 x0 = v - i + dot(i, C.xx);
      vec2 i1 = (x0.x > x0.y) ? vec2(1.0, 0.0) : vec2(0.0, 1.0);
      vec4 x12 = x0.xyxy + C.xxzz;
      x12.xy -= i1;
      i = mod289(i);
      vec3 p = permute(permute(i.y + vec3(0.0, i1.y, 1.0)) + i.x + vec3(0.0, i1.x, 1.0));
      vec3 m = max(0.5 - vec3(dot(x0, x0), dot(x12.xy, x12.xy), dot(x12.zw, x12.zw)), 0.0);
      m = m * m;
      m = m * m;
      vec3 x = 2.0 * fract(p * C.www) - 1.0;
      vec3 h = abs(x) - 0.5;
      vec3 ox = floor(x + 0.5);
      vec3 a0 = x - ox;
      m *= 1.79284291400159 - 0.85373472095314 * (a0 * a0 + h * h);
      vec3 g;
      g.x  = a0.x * x0.x  + h.x * x0.y;
      g.yz = a0.yz * x12.xz + h.yz * x12.yw;
      return 130.0 * dot(m, g);
    }

    float fbm5(vec2 p) {
      float v = 0.0;
      float a = 0.52;
      mat2 rot = mat2(0.82, 0.57, -0.57, 0.82);
      for (int i = 0; i < 5; i++) {
        v += a * (snoise(p) * 0.5 + 0.5);
        p = rot * p * 2.03 + vec2(7.3, 3.9);
        a *= 0.49;
      }
      return v;
    }

    float fbm3(vec2 p) {
      float v = 0.0;
      float a = 0.55;
      mat2 rot = mat2(0.82, 0.57, -0.57, 0.82);
      for (int i = 0; i < 3; i++) {
        v += a * (snoise(p) * 0.5 + 0.5);
        p = rot * p * 2.03 + vec2(7.3, 3.9);
        a *= 0.50;
      }
      return v;
    }

    vec2 curlOffset(vec2 p) {
      float n1 = snoise(p);
      float n2 = snoise(p + vec2(5.2, 1.3));
      return vec2(n2, -n1);
    }

    float hash12(vec2 p) {
      vec3 p3 = fract(vec3(p.xyx) * 0.1031);
      p3 += dot(p3, p3.yzx + 33.33);
      return fract((p3.x + p3.y) * p3.z);
    }

    vec2 hash22(vec2 p) {
      vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
      p3 += dot(p3, p3.yzx + 33.33);
      return fract((p3.xx + p3.yz) * p3.zy);
    }

    vec3 evalPhase(float s, vec3 c0, vec3 c1, vec3 c2, vec3 c3) {
      float w1 = smoothstep(0.00, 0.34, s);
      float w2 = smoothstep(0.34, 0.67, s);
      float w3 = smoothstep(0.67, 1.00, s);
      vec3 c = mix(c0, c1, w1);
      c = mix(c, c2, w2);
      c = mix(c, c3, w3);
      return c;
    }

    float evalPhase1(float s, float v0, float v1, float v2, float v3) {
      float w1 = smoothstep(0.00, 0.34, s);
      float w2 = smoothstep(0.34, 0.67, s);
      float w3 = smoothstep(0.67, 1.00, s);
      float v = mix(v0, v1, w1);
      v = mix(v, v2, w2);
      v = mix(v, v3, w3);
      return v;
    }

    float hgPhase(float cosTheta, float g) {
      float g2 = g * g;
      float denom = max(1.0 + g2 - 2.0 * g * cosTheta, 0.0001);
      return (1.0 - g2) / (4.0 * 3.14159265 * denom * sqrt(denom));
    }

    vec3 acesFilm(vec3 x) {
      const float a = 2.51;
      const float b = 0.03;
      const float c = 2.43;
      const float d = 0.59;
      const float e = 0.14;
      return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
    }

    float sampleShadowCloud(vec2 skyP, float skyY, float horizonSpan, float s, float stormAmt, float nightClear, float drift) {
      float yClamped = max(skyY, -0.04);
      float hLocal = clamp(skyY / horizonSpan, 0.0, 1.0);
      float ceilingMask = smoothstep(-0.04, 0.15, skyY) * (1.0 - smoothstep(0.76, 1.04, hLocal) * 0.45);
      if (ceilingMask <= 0.001) return 0.0;

      float invYm = 1.0 / (yClamped + 0.28);
      vec2 cm = vec2(skyP.x * invYm * 0.72, invYm * 0.86);
      vec2 shearM = vec2(cm.x + cm.y * mix(0.24, 0.68, stormAmt), cm.y * 1.45);
      vec2 warpM = curlOffset(shearM * 0.36 + vec2(drift * 0.55 + s * 0.75, -s * 0.4));
      float baseM = fbm3(shearM * vec2(0.54, 1.04) + warpM * 0.62 + vec2(drift, -s * 0.52));

      float invYc = 1.0 / (yClamped + 0.54);
      vec2 cc = vec2(skyP.x * invYc * 0.92, invYc * 0.95);
      vec2 shearC = vec2(cc.x + cc.y * 0.78, cc.y * 2.15);
      float baseC = fbm3(shearC * vec2(0.75, 1.65) + warpM * 0.28 + vec2(drift * 1.35, 2.4 + s * 0.35));

      float thresh = mix(0.46, 0.33, stormAmt) + nightClear * 0.10;
      float stormBreak = stormAmt * exp(-max(skyY, 0.0) * 11.0) * 0.22;
      float cumulus = smoothstep(thresh + stormBreak, thresh + 0.36 + stormBreak, baseM) * ceilingMask;
      float cirrus  = smoothstep(0.56, 0.88, baseC) * smoothstep(0.05, 0.38, skyY) * 0.35;

      return clamp(cumulus + cirrus * (1.0 - cumulus * 0.6), 0.0, 1.0);
    }

    vec3 evalStarLayer(
      vec2 starPlane,
      float scale,
      float thresh,
      float pixelPerUnit,
      float timeVal,
      float motion,
      float haloGain
    ) {
      vec2 st = starPlane * scale;
      vec2 cell = floor(st);
      vec2 f = fract(st);
      float presence = hash12(cell + vec2(19.7, 41.3));
      if (presence < thresh) return vec3(0.0);

      vec2 rnd = hash22(cell);
      vec2 center = 0.18 + 0.64 * rnd;
      float distPx = length(f - center) * (pixelPerUnit / scale);
      float mag = smoothstep(thresh, 1.0, presence);

      float core = exp(-distPx * distPx * 0.88);
      float halo = exp(-distPx * 0.52) * haloGain * mag;
      float twinkle = 0.78 + 0.22 * sin(timeVal * (1.1 + rnd.x * 2.1) * motion + rnd.y * 62.83);

      vec3 coolStar = vec3(0.76, 0.86, 1.00);
      vec3 midStar  = vec3(1.00, 0.97, 0.92);
      vec3 warmStar = vec3(1.00, 0.82, 0.62);
      vec3 tint = rnd.x < 0.55
        ? mix(coolStar, midStar, rnd.x / 0.55)
        : mix(midStar, warmStar, (rnd.x - 0.55) / 0.45);

      return tint * (core * (0.45 + 0.85 * mag) + halo) * twinkle;
    }

    void main() {
      float aspect = uRes.x / max(uRes.y, 1.0);
      float wideAspect = mix(aspect, 1.08, smoothstep(1.0, 0.52, aspect) * 0.45);
      vec2 uv = vUv;
      float s = clamp(uScroll, 0.0, 1.0);

      float horizonY = mix(0.15, 0.09, s);
      float horizonSpan = max(1.0 - horizonY, 0.001);
      float y = uv.y - horizonY;
      float h = clamp(y / horizonSpan, 0.0, 1.0);
      vec2 p = vec2((uv.x - 0.5) * wideAspect, y);

      float stormAmt   = exp(-pow((s - 0.67) / 0.16, 2.0));
      float duskAmt    = exp(-pow((s - 0.34) / 0.18, 2.0));
      float nightVis   = smoothstep(0.70, 0.97, s);
      float nightClear = smoothstep(0.74, 0.99, s);

      // 1. FUEL atmospheric color science across 4 scroll phases
      vec3 dZen = evalPhase(s,
        vec3(0.08, 0.11, 0.17),
        vec3(0.08, 0.05, 0.09),
        vec3(0.06, 0.10, 0.14),
        vec3(0.03, 0.05, 0.10)
      );

      vec3 dMid = evalPhase(s,
        vec3(0.42, 0.27, 0.15),
        vec3(0.56, 0.16, 0.06),
        vec3(0.18, 0.22, 0.23),
        vec3(0.07, 0.11, 0.19)
      );

      vec3 dHor = evalPhase(s,
        vec3(0.92, 0.73, 0.45),
        vec3(0.96, 0.42, 0.12),
        vec3(0.82, 0.72, 0.44),
        vec3(0.38, 0.14, 0.07)
      );

      vec3 dSun = evalPhase(s,
        vec3(1.00, 0.88, 0.62),
        vec3(1.00, 0.48, 0.14),
        vec3(0.92, 0.84, 0.54),
        vec3(0.62, 0.24, 0.10)
      );

      vec3 dCloudLit = evalPhase(s,
        vec3(0.94, 0.76, 0.50),
        vec3(0.96, 0.42, 0.14),
        vec3(0.68, 0.66, 0.48),
        vec3(0.28, 0.16, 0.14)
      );

      vec3 dCloudShd = evalPhase(s,
        vec3(0.12, 0.13, 0.17),
        vec3(0.10, 0.05, 0.08),
        vec3(0.07, 0.10, 0.12),
        vec3(0.03, 0.05, 0.09)
      );

      // Native Light Mode palette
      vec3 lZen = evalPhase(s,
        vec3(0.84, 0.88, 0.92),
        vec3(0.87, 0.83, 0.86),
        vec3(0.77, 0.82, 0.86),
        vec3(0.80, 0.83, 0.89)
      );

      vec3 lMid = evalPhase(s,
        vec3(0.93, 0.89, 0.80),
        vec3(0.95, 0.82, 0.73),
        vec3(0.84, 0.87, 0.87),
        vec3(0.88, 0.87, 0.89)
      );

      vec3 lHor = evalPhase(s,
        vec3(0.99, 0.91, 0.73),
        vec3(0.99, 0.78, 0.60),
        vec3(0.96, 0.92, 0.79),
        vec3(0.95, 0.83, 0.75)
      );

      vec3 lSun = evalPhase(s,
        vec3(1.00, 0.95, 0.80),
        vec3(1.00, 0.78, 0.56),
        vec3(0.98, 0.95, 0.84),
        vec3(0.96, 0.82, 0.70)
      );

      vec3 lCloudLit = evalPhase(s,
        vec3(1.00, 0.98, 0.93),
        vec3(1.00, 0.93, 0.86),
        vec3(0.97, 0.97, 0.93),
        vec3(0.96, 0.92, 0.90)
      );

      vec3 lCloudShd = evalPhase(s,
        vec3(0.76, 0.73, 0.68),
        vec3(0.78, 0.67, 0.64),
        vec3(0.67, 0.72, 0.76),
        vec3(0.73, 0.75, 0.81)
      );

      vec3 zenCol   = mix(dZen, lZen, uLightMode);
      vec3 midCol   = mix(dMid, lMid, uLightMode);
      vec3 horCol   = mix(dHor, lHor, uLightMode);
      vec3 sunCol   = mix(dSun, lSun, uLightMode);
      vec3 cloudLit = mix(dCloudLit, lCloudLit, uLightMode);
      vec3 cloudShd = mix(dCloudShd, lCloudShd, uLightMode);

      // 2. Sky dome gradient
      float stormHorMask = mix(1.0, 0.35 + 0.65 * exp(-pow((uv.x - 0.44) * 1.65, 2.0)), stormAmt * 0.72);
      vec3 activeHor = mix(midCol * 1.15, horCol, stormHorMask);

      float midCurve  = smoothstep(0.0, 0.46, h);
      float highCurve = smoothstep(0.32, 0.96, h);
      vec3 sky = mix(activeHor, midCol, midCurve);
      sky = mix(sky, zenCol, highCurve);

      vec3 subGroundDark  = mix(dZen * 0.62, dHor * 0.28, 0.48);
      vec3 subGroundLight = mix(lMid * 0.94, lHor * 0.92, 0.55);
      vec3 subGround = mix(subGroundDark, subGroundLight, uLightMode);
      sky = mix(sky, subGround, smoothstep(0.02, -0.15, y));

      // 3. Solar trajectory & Mie scattering
      vec2 sunUv = vec2(
        evalPhase1(s, 0.68, 0.55, 0.42, 0.30),
        evalPhase1(s, 0.30, 0.19, 0.11, 0.02)
      );
      vec2 sunPos = vec2((sunUv.x - 0.5) * wideAspect, sunUv.y - horizonY);
      vec2 toSunVec = sunPos - p;
      float sunDist = length(toSunVec);

      vec3 viewDir = normalize(vec3(p.x, y, 0.82));
      vec3 sunDir3 = normalize(vec3(sunPos.x, sunPos.y, 0.82));
      float cosTheta = clamp(dot(viewDir, sunDir3), -1.0, 1.0);

      float sunVis = (1.0 - 0.32 * stormAmt) * (1.0 - smoothstep(0.68, 0.96, s) * 0.82);
      float hgMie  = hgPhase(cosTheta, 0.76) * 0.55 + hgPhase(cosTheta, 0.36) * 0.35;

      // 4. Starry desert night & diagonal Milky Way
      float nightAlpha = nightVis * (1.0 - uLightMode);
      if (nightAlpha > 0.005) {
        float upperMask = smoothstep(0.12, 0.50, h);
        vec2 mwShift = vec2((uv.x - 0.47) * wideAspect, uv.y - 0.62);
        mat2 mwRot = mat2(0.88, -0.47, 0.47, 0.88);
        vec2 mw = mwRot * mwShift;
        float mwEnv = exp(-mw.y * mw.y * 13.5) * exp(-mw.x * mw.x * 0.55);
        float mwCloud = fbm5(mw * vec2(2.4, 5.2) + vec2(1.7, 4.3));
        float darkRift = smoothstep(0.42, 0.76, fbm3(mw * vec2(3.1, 8.5) + 6.2)) * exp(-mw.y * mw.y * 52.0);

        vec3 nebulaTint = mix(vec3(0.12, 0.17, 0.30), vec3(0.24, 0.18, 0.27), smoothstep(-0.3, 0.4, mw.x));
        float mwLum = max(mwEnv * (0.45 + 0.85 * mwCloud) * (1.0 - darkRift * 0.72), 0.0);
        sky += nebulaTint * mwLum * upperMask * nightAlpha * 0.62;

        vec2 starPlane = vec2((uv.x - 0.5) * aspect, uv.y + s * 0.045);
        float faintThresh = mix(0.82, 0.58, clamp(mwEnv * 1.25, 0.0, 1.0));
        vec3 starsFaint  = evalStarLayer(starPlane, 62.0, faintThresh, uRes.y, uTime, uMotion, 0.08);
        vec3 starsBright = evalStarLayer(starPlane + vec2(3.7, 1.9), 25.0, 0.86, uRes.y, uTime + 11.0, uMotion, 0.28);
        sky += (starsFaint * 0.68 + starsBright * 1.05) * upperMask * nightAlpha;
      }

      // 5. Perspective-tilted curl-warped FUEL cloud layers
      float drift = uTime * mix(0.014, 0.038, stormAmt) * uMotion;
      float yClamped = max(y, -0.04);
      float ceilingMask = smoothstep(-0.04, 0.16, y) * (1.0 - smoothstep(0.76, 1.04, h) * 0.42);

      float invYc = 1.0 / (yClamped + 0.54);
      vec2 cc = vec2(p.x * invYc * 0.92, invYc * 0.95);
      vec2 shearC = vec2(cc.x + cc.y * 0.78, cc.y * 2.15);
      vec2 warpC  = curlOffset(shearC * 0.45 + vec2(drift * 0.7, s * 0.5 + 2.1));
      float cirrusRaw = fbm5(shearC * vec2(0.75, 1.65) + warpC * 0.35 + vec2(drift * 1.35, 2.4 + s * 0.35));
      float cirrusDensity = smoothstep(0.54, 0.88, cirrusRaw)
                          * smoothstep(0.04, 0.36, y)
                          * (1.0 - nightClear * 0.35);

      float invYm = 1.0 / (yClamped + 0.28);
      vec2 cm = vec2(p.x * invYm * 0.72, invYm * 0.86);
      vec2 shearM = vec2(cm.x + cm.y * mix(0.24, 0.68, stormAmt), cm.y * 1.45);
      vec2 warpM  = curlOffset(shearM * 0.36 + vec2(drift * 0.55 + s * 0.75, -s * 0.4));
      vec2 detailWarp = vec2(
        fbm3(shearM * 0.85 + warpM * 0.5 + vec2(drift * 0.9, 1.4)),
        fbm3(shearM * 0.85 - warpM * 0.5 + vec2(-drift * 0.6, 5.1))
      );
      float cumulusMacro = fbm5(shearM * vec2(0.54, 1.04) + warpM * 0.62 + (detailWarp - 0.5) * 0.38 + vec2(drift, -s * 0.52));

      float thresh = mix(0.46, 0.32, stormAmt) + nightClear * 0.10;
      float stormBreak = stormAmt * exp(-max(y, 0.0) * 11.0) * 0.22;
      float cumulusDensity = smoothstep(thresh + stormBreak, thresh + 0.38 + stormBreak, cumulusMacro) * ceilingMask;

      float localDensity = clamp(cumulusDensity + cirrusDensity * 0.45 * (1.0 - cumulusDensity * 0.65), 0.0, 1.0);

      // 6. 4-step directional sun-shadow raymarch & crepuscular god-rays
      float accumShadow = 0.0;
      float shaftShadow = 0.0;
      float dither = (hash12(gl_FragCoord.xy + fract(uTime * 0.17 * uMotion) * 23.0) - 0.5);

      float stepFrac = 0.062;
      float stepWeight = 0.34;
      for (int i = 0; i < 4; i++) {
        float selfFrac  = (i == 0) ? min(stepFrac, 0.042 / max(sunDist, 0.05)) : stepFrac;
        float shaftFrac = clamp(stepFrac * (1.0 + dither * 0.10), 0.01, 0.96);

        vec2 selfP  = p + toSunVec * selfFrac;
        vec2 shaftP = p + toSunVec * shaftFrac;

        float dSelf = sampleShadowCloud(selfP, selfP.y, horizonSpan, s, stormAmt, nightClear, drift);
        float dShaft = (i == 0)
          ? dSelf
          : sampleShadowCloud(shaftP, shaftP.y, horizonSpan, s, stormAmt, nightClear, drift);

        accumShadow += dSelf * stepWeight;
        shaftShadow += dShaft * 0.28;

        stepFrac *= 2.18;
        stepWeight *= 0.88;
      }

      float transmittance = exp(-accumShadow * 2.6);
      float shaftTrans    = exp(-shaftShadow * 2.6);
      float powder        = 1.0 - exp(-localDensity * 4.0);

      float solarCore   = exp(-sunDist * 7.5) * 0.62;
      float solarHalo   = exp(-sunDist * 2.1) * 0.38;
      float horizAnamorphic = exp(-abs(y - max(sunPos.y * 0.35, 0.0)) * 5.2) * exp(-abs(toSunVec.x) * 0.95) * 0.36;

      float shaftEnvelope = (hgMie * 0.92 + exp(-sunDist * 1.45) * 0.42)
                          * smoothstep(-0.14, 0.72, y)
                          * (0.45 + 0.55 * pow(1.0 - h, 1.25));
      vec3 crepuscularRays = sunCol * shaftEnvelope * mix(0.14, 1.0, shaftTrans) * sunVis * mix(0.88, 0.42, uLightMode);
      vec3 directSolar     = sunCol * (solarCore * shaftTrans + solarHalo * mix(0.35, 1.0, shaftTrans) + horizAnamorphic * 0.75)
                           * sunVis * mix(1.0, 0.48, uLightMode);

      sky += crepuscularRays + directSolar;

      // 7. Distant painterly Drownington tornado funnel silhouette
      if (stormAmt > 0.01 && y > -0.08 && y < 0.34) {
        float ft = uTime * uMotion;
        float fy = clamp((y + 0.02) / 0.26, 0.0, 1.0);

        float spineBend = 0.024 * sin(fy * 3.3 - ft * 0.38)
                        + 0.026 * (fy * fy)
                        + 0.010 * snoise(vec2(fy * 2.4, ft * 0.20));
        float funnelCenter = -0.26 * wideAspect + spineBend;
        float dx = p.x - funnelCenter;

        float radius = mix(0.013, 0.044, pow(fy, 1.80)) + 0.088 * pow(fy, 4.1);
        vec2 vortexUv = vec2(
          dx / max(radius, 0.007) * 1.15 + ft * 0.82 + fy * 3.4,
          fy * 5.2 - ft * 0.44
        );
        float swirlFbm = fbm5(vortexUv * 0.88);
        float warpedDist = abs(dx + (swirlFbm - 0.5) * radius * 0.68) / max(radius, 0.007);

        float columnCore = exp(-warpedDist * warpedDist * 1.68);
        float vertBlend  = smoothstep(-0.045, 0.012, y) * (1.0 - smoothstep(0.19, 0.29, y));

        float skirtDist = length(vec2(dx * 0.52, (y + 0.008) * 2.35));
        float debrisSkirt = exp(-skirtDist * skirtDist * 88.0)
                          * (0.52 + 0.48 * fbm3(vec2(dx * 13.0 - ft * 0.75, y * 16.0)));

        float funnelAlpha = clamp(columnCore * (0.66 + 0.40 * swirlFbm) * vertBlend + debrisSkirt * 0.52, 0.0, 1.0)
                          * stormAmt * 0.72;

        float rightFlank = clamp(dx / max(radius, 0.008) * 0.5 + 0.5, 0.0, 1.0);
        vec3 funnelBodyDark  = mix(vec3(0.05, 0.07, 0.09), activeHor * 0.46, 0.34 + 0.24 * (1.0 - fy));
        vec3 funnelBodyLight = mix(vec3(0.60, 0.66, 0.70), activeHor * 0.88, 0.38 + 0.22 * (1.0 - fy));
        vec3 funnelCol = mix(funnelBodyDark, funnelBodyLight, uLightMode);
        funnelCol += sunCol * rightFlank * exp(-warpedDist * 1.15) * mix(0.24, 0.14, uLightMode);

        sky = mix(sky, funnelCol, funnelAlpha);
      }

      // 8. Volumetric 3D cloud lighting, silver/copper rims & sheet lightning
      float cirrusLitFactor = clamp(0.35 + transmittance * 0.55 + hgMie * 0.45, 0.0, 1.0);
      vec3 cirrusCol = mix(cloudShd, mix(cloudLit, sunCol, 0.35), cirrusLitFactor);
      cirrusCol = mix(cirrusCol, activeHor, exp(-max(y, 0.0) * 5.0) * 0.45);
      sky = mix(sky, cirrusCol, cirrusDensity * mix(0.42, 0.34, uLightMode));

      float beerPowder = transmittance * (0.28 + 0.72 * powder);
      float silverRim  = transmittance * (1.0 - cumulusDensity * 0.52) * (0.35 + hgMie * 1.55) * sunVis;
      float horizonBounce = pow(1.0 - h, 2.6) * (0.28 + 0.30 * duskAmt + 0.24 * nightVis);

      float directLight = clamp(beerPowder * (0.72 + hgMie * 0.85) + horizonBounce, 0.0, 1.0);
      vec3 cumulusCol = mix(cloudShd, cloudLit, directLight);
      cumulusCol += sunCol * silverRim * mix(0.85, 0.38, uLightMode);

      if (stormAmt > 0.01 && uLightMode < 0.98) {
        float lt = uTime * uMotion;
        float pulseA = pow(max(0.0, sin(lt * 0.67 + 0.4) * sin(lt * 1.93 + 1.1)), 10.0)
                     * (0.62 + 0.38 * sin(lt * 11.3));
        float pulseB = pow(max(0.0, sin(lt * 0.51 + 2.6) * sin(lt * 1.57 + 3.3)), 12.0)
                     * (0.62 + 0.38 * sin(lt * 13.9 + 1.2));

        float cellA = exp(-length(p - vec2(-0.22 * wideAspect, 0.29)) * 3.1);
        float cellB = exp(-length(p - vec2( 0.17 * wideAspect, 0.37)) * 2.8);
        float fissureMask = smoothstep(0.08, 0.48, cumulusDensity) * (1.0 - 0.55 * smoothstep(0.68, 0.98, cumulusDensity));
        float sheetGlow = (pulseA * cellA + pulseB * cellB + 0.035 * cellA * uMotion) * fissureMask * stormAmt * (1.0 - uLightMode);
        cumulusCol += vec3(0.64, 0.78, 0.98) * sheetGlow * 0.95;
      }

      float aerialHaze = exp(-max(y, 0.0) * 6.2) * 0.56;
      cumulusCol = mix(cumulusCol, activeHor, aerialHaze);

      float cloudOpacity = mix(0.78, 0.88, stormAmt) * mix(1.0, 0.68, uLightMode);
      sky = mix(sky, cumulusCol, cumulusDensity * cloudOpacity);

      // 9. Low-altitude blowing desert dust / horizon mist veil
      float dustBand = smoothstep(0.30, 0.0, uv.y);
      if (dustBand > 0.002) {
        float windDir = mix(1.0, -1.35, stormAmt);
        float dustDrift = uTime * mix(0.048, 0.115, stormAmt) * windDir * uMotion;

        vec2 dUv1 = vec2(p.x * 1.35 + dustDrift + s * 0.75, uv.y * 6.8);
        vec2 dWarp = curlOffset(dUv1 * 0.65 + vec2(dustDrift * 0.4, 3.1));
        float sheet1 = fbm5(dUv1 + dWarp * 0.55);
        float sheet2 = fbm3(vec2(p.x * 2.10 + dustDrift * 1.55 - 4.2, uv.y * 10.5) - dWarp * 0.35);

        float dustDensity = smoothstep(0.34, 0.84, sheet1 * 0.68 + sheet2 * 0.38) * dustBand * dustBand;
        float sunSideGlow = exp(-abs(p.x - sunPos.x) * 1.35) * sunVis;

        vec3 dustBase = mix(
          mix(dMid * 0.65, dHor * 0.92, 0.65),
          mix(lMid, lHor, 0.72),
          uLightMode
        );
        vec3 dustCol = dustBase + sunCol * sunSideGlow * mix(0.38, 0.18, uLightMode);
        float dustAlpha = mix(0.46, 0.58, duskAmt * 0.5 + stormAmt * 0.5) * mix(1.0, 0.52, uLightMode);
        sky = mix(sky, dustCol, dustDensity * dustAlpha);
      }

      // 10. ACES filmic tone mapping, framing & monochrome dither
      vec3 darkToned  = acesFilm(sky * 1.14);
      vec3 lightToned = clamp(mix(sky, acesFilm(sky * 1.72), 0.32), 0.0, 1.0);
      vec3 col = mix(darkToned, lightToned, uLightMode);

      vec2 vigUv = (uv - 0.5) * vec2(0.76, 0.84);
      float vig = 1.0 - dot(vigUv, vigUv) * mix(0.18, 0.04, uLightMode);
      col *= clamp(vig, 0.85, 1.0);

      float tSeed = fract(uTime * 0.23 * uMotion) * 19.0;
      float d1 = hash12(gl_FragCoord.xy + tSeed);
      float d2 = hash12(gl_FragCoord.xy * 1.37 + tSeed + 7.3);
      col += (d1 + d2 - 1.0) / 128.0;

      gl_FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
    }
  `;

  var PARTICLE_VS = `
    attribute vec3  aPosition;
    attribute float aSeed;
    attribute float aSize;
    attribute float aSpeed;

    uniform mat4  uProj;
    uniform float uTime;
    uniform float uScroll;
    uniform float uMotion;
    uniform vec2  uWindOffset;
    uniform float uViewportHeight;
    uniform float uPixelRatio;

    varying float vSeed;
    varying float vAlpha;
    varying float vBokehHint;
    varying float vScreenY;

    void main() {
      vSeed = aSeed;

      float t = uTime * uMotion;
      float swayX = sin(t * (0.42 + aSpeed * 0.25) + aSeed * 37.7) * 0.48 * uMotion;
      float swayY = cos(t * (0.36 + aSpeed * 0.22) + aSeed * 53.1) * 0.38 * uMotion;

      float wx = mod(aPosition.x + uWindOffset.x * aSpeed + swayX + 9.0, 18.0) - 9.0;
      float wy = mod(aPosition.y + uScroll * 10.0 + uWindOffset.y * aSpeed + swayY + 14.0, 28.0) - 14.0;
      float wz = aPosition.z;

      vec4 mvPosition = vec4(wx, wy, wz, 1.0);
      gl_Position = uProj * mvPosition;

      vScreenY = gl_Position.y / max(gl_Position.w, 0.0001) * 0.5 + 0.5;

      float depth = max(-mvPosition.z, 1.0);
      float dofBlur = 1.0 + 1.35 * smoothstep(5.4, 2.5, depth);
      vBokehHint = smoothstep(1.15, 2.1, dofBlur);

      float ptSize = aSize * dofBlur * (uPixelRatio * uViewportHeight * 0.025) / depth;
      gl_PointSize = clamp(ptSize, 2.4, 42.0 * uPixelRatio);

      float edgeFadeX = smoothstep(9.0, 7.0, abs(wx));
      float edgeFadeY = smoothstep(14.0, 11.2, abs(wy));
      float dofAtten  = 1.0 / (0.68 + 0.32 * dofBlur * dofBlur);
      float distFade  = smoothstep(16.5, 4.5, depth) * 0.55 + 0.45;

      vAlpha = edgeFadeX * edgeFadeY * dofAtten * distFade;
    }
  `;

  var PARTICLE_FS = `
    precision highp float;

    uniform float uTime;
    uniform float uScroll;
    uniform float uLightMode;
    uniform float uMotion;

    varying float vSeed;
    varying float vAlpha;
    varying float vBokehHint;
    varying float vScreenY;

    vec3 evalPhase(float s, vec3 c0, vec3 c1, vec3 c2, vec3 c3) {
      float w1 = smoothstep(0.00, 0.34, s);
      float w2 = smoothstep(0.34, 0.67, s);
      float w3 = smoothstep(0.67, 1.00, s);
      vec3 c = mix(c0, c1, w1);
      c = mix(c, c2, w2);
      c = mix(c, c3, w3);
      return c;
    }

    void main() {
      vec2 c = gl_PointCoord * 2.0 - 1.0;
      float r2 = dot(c, c);
      if (r2 > 1.0) discard;

      float coreDisc  = exp(-r2 * 4.5) * smoothstep(1.0, 0.70, r2);
      float bokehRing = smoothstep(0.26, 0.60, r2) * smoothstep(0.96, 0.64, r2) * vBokehHint * 0.16;
      float bokeh     = coreDisc + bokehRing;

      float s = clamp(uScroll, 0.0, 1.0);

      vec3 dDesert   = mix(vec3(0.96, 0.78, 0.46), vec3(1.00, 0.92, 0.72), vSeed);
      vec3 dWildfire = mix(vec3(1.00, 0.38, 0.08), vec3(1.00, 0.74, 0.24), vSeed);
      vec3 dStorm    = mix(vec3(0.60, 0.74, 0.84), vec3(0.86, 0.84, 0.66), vSeed * 0.65);

      float isCampfireSpark = smoothstep(0.46, 0.02, vScreenY) * step(0.38, vSeed);
      vec3 dNight = mix(
        vec3(0.42, 0.54, 0.76) * 0.36,
        mix(vec3(1.00, 0.44, 0.12), vec3(1.00, 0.72, 0.28), fract(vSeed * 3.7)),
        isCampfireSpark
      );

      vec3 darkCol = evalPhase(s, dDesert, dWildfire, dStorm, dNight);

      vec3 lDesert   = mix(vec3(0.76, 0.58, 0.28), vec3(0.92, 0.78, 0.48), vSeed);
      vec3 lWildfire = mix(vec3(0.82, 0.36, 0.16), vec3(0.92, 0.56, 0.32), vSeed);
      vec3 lStorm    = mix(vec3(0.50, 0.58, 0.65), vec3(0.68, 0.72, 0.74), vSeed);
      vec3 lNight    = mix(vec3(0.58, 0.60, 0.70), vec3(0.82, 0.48, 0.30), isCampfireSpark);

      vec3 lightCol = evalPhase(s, lDesert, lWildfire, lStorm, lNight);

      float duskSpark = exp(-pow((s - 0.34) / 0.22, 2.0)) + isCampfireSpark * smoothstep(0.70, 0.98, s);
      float flicker = 1.0 + duskSpark * 0.28 * sin(uTime * (2.6 + vSeed * 4.2) * uMotion + vSeed * 47.0);

      float phaseOpacity = mix(0.46, 0.64, clamp(duskSpark, 0.0, 1.0));
      float blendCross = 1.0 - 0.45 * exp(-pow((uLightMode - 0.5) / 0.12, 2.0));
      float modeOpacity = mix(phaseOpacity, 0.24, uLightMode) * blendCross;

      vec3 finalCol = mix(darkCol, lightCol, uLightMode) * flicker;
      float alpha = clamp(bokeh * vAlpha * modeOpacity, 0.0, 1.0);

      gl_FragColor = vec4(finalCol, alpha);
    }
  `;

  function initFuelSky() {
    var canvas = document.getElementById('fuel-world-canvas');
    if (!canvas) return;

    var motionQuery = window.matchMedia
      ? window.matchMedia('(prefers-reduced-motion: reduce)')
      : null;
    var reducedMotion = Boolean(motionQuery && motionQuery.matches);
    var isMobile = window.innerWidth < 768;

    var ctxOpts = {
      antialias: false,
      alpha: false,
      depth: false,
      stencil: false,
      powerPreference: 'high-performance'
    };
    var gl = canvas.getContext('webgl2', ctxOpts) ||
             canvas.getContext('webgl', ctxOpts) ||
             canvas.getContext('experimental-webgl', ctxOpts);
    if (!gl) {
      canvas.dataset.state = 'fallback';
      return;
    }

    var particleCount = isMobile ? 112 : 144;
    var particleData = new Float32Array(particleCount * 6);
    for (var i = 0; i < particleCount; i++) {
      var base = i * 6;
      particleData[base + 0] = (Math.random() * 2 - 1) * 9.0;
      particleData[base + 1] = (Math.random() * 2 - 1) * 14.0;
      particleData[base + 2] = -2.5 - Math.pow(Math.random(), 0.88) * 13.5;
      particleData[base + 3] = Math.random();
      particleData[base + 4] = 0.55 + Math.pow(Math.random(), 1.55) * 1.65;
      particleData[base + 5] = 0.55 + Math.random() * 0.90;
    }

    var skyProg = null;
    var skyLoc = null;
    var quadBuf = null;

    var ptProg = null;
    var ptLoc = null;
    var ptBuf = null;

    function buildGLResources() {
      skyProg = createProgram(gl, SKY_VS, SKY_FS);
      ptProg  = createProgram(gl, PARTICLE_VS, PARTICLE_FS);
      if (!skyProg || !ptProg) return false;

      skyLoc = {
        aPos:       gl.getAttribLocation(skyProg, 'aPos'),
        uRes:       gl.getUniformLocation(skyProg, 'uRes'),
        uTime:      gl.getUniformLocation(skyProg, 'uTime'),
        uScroll:    gl.getUniformLocation(skyProg, 'uScroll'),
        uLightMode: gl.getUniformLocation(skyProg, 'uLightMode'),
        uMotion:    gl.getUniformLocation(skyProg, 'uMotion')
      };

      quadBuf = gl.createBuffer();
      gl.bindBuffer(gl.ARRAY_BUFFER, quadBuf);
      gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 3, -1, -1, 3]), gl.STATIC_DRAW);

      ptLoc = {
        aPosition:       gl.getAttribLocation(ptProg, 'aPosition'),
        aSeed:           gl.getAttribLocation(ptProg, 'aSeed'),
        aSize:           gl.getAttribLocation(ptProg, 'aSize'),
        aSpeed:          gl.getAttribLocation(ptProg, 'aSpeed'),
        uProj:           gl.getUniformLocation(ptProg, 'uProj'),
        uTime:           gl.getUniformLocation(ptProg, 'uTime'),
        uScroll:         gl.getUniformLocation(ptProg, 'uScroll'),
        uLightMode:      gl.getUniformLocation(ptProg, 'uLightMode'),
        uMotion:         gl.getUniformLocation(ptProg, 'uMotion'),
        uWindOffset:     gl.getUniformLocation(ptProg, 'uWindOffset'),
        uViewportHeight: gl.getUniformLocation(ptProg, 'uViewportHeight'),
        uPixelRatio:     gl.getUniformLocation(ptProg, 'uPixelRatio')
      };

      ptBuf = gl.createBuffer();
      gl.bindBuffer(gl.ARRAY_BUFFER, ptBuf);
      gl.bufferData(gl.ARRAY_BUFFER, particleData, gl.STATIC_DRAW);

      gl.disable(gl.DEPTH_TEST);
      gl.disable(gl.CULL_FACE);
      return true;
    }

    if (!buildGLResources()) {
      canvas.dataset.state = 'fallback';
      return;
    }

    var dpr = Math.min(window.devicePixelRatio || 1, isMobile ? 1.25 : 1.5);
    var cssW = 1;
    var cssH = 1;
    var lastWidth = 0;
    var lastHeight = 0;
    var projMatrix = new Float32Array(16);

    function resize(force) {
      var rect = canvas.getBoundingClientRect();
      var w = Math.max(Math.round(rect.width || window.innerWidth), 1);
      var h = Math.max(Math.round(rect.height || window.innerHeight), 1);
      if (!force && isMobile && w === lastWidth && Math.abs(h - lastHeight) < 120) {
        return;
      }
      lastWidth = w;
      lastHeight = h;
      cssW = w;
      cssH = h;
      dpr = Math.min(window.devicePixelRatio || 1, isMobile ? 1.25 : 1.5);

      var pixelW = Math.max(Math.round(w * dpr), 1);
      var pixelH = Math.max(Math.round(h * dpr), 1);
      if (canvas.width !== pixelW || canvas.height !== pixelH) {
        canvas.width = pixelW;
        canvas.height = pixelH;
      }
      gl.viewport(0, 0, pixelW, pixelH);
      makePerspective(projMatrix, 46, w / h, 0.5, 36.0);
    }
    resize(true);
    window.addEventListener('resize', function () { resize(false); }, { passive: true });
    window.addEventListener('orientationchange', function () {
      window.setTimeout(function () { resize(true); }, 120);
    }, { passive: true });

    var pageMode = document.body.getAttribute('data-sky-range') || 'full';
    var rangeStart = pageMode === 'sub' ? 0.12 : 0.0;
    var rangeEnd   = pageMode === 'sub' ? 0.95 : 1.0;

    var targetScroll = rangeStart;
    var smoothScroll = rangeStart;
    var targetLight  = isLightScheme() ? 1.0 : 0.0;
    var smoothLight  = targetLight;
    var windOffsetX  = 0.0;
    var windOffsetY  = 0.0;

    function readScroll() {
      var maxScroll = Math.max(document.documentElement.scrollHeight - window.innerHeight, 1);
      var raw = clamp(window.scrollY / maxScroll, 0, 1);
      targetScroll = lerp(rangeStart, rangeEnd, raw);
    }
    readScroll();
    smoothScroll = targetScroll;

    window.addEventListener('scroll', readScroll, { passive: true });
    window.addEventListener('resize', readScroll, { passive: true });
    if (typeof ResizeObserver !== 'undefined') {
      var docResizeObs = new ResizeObserver(readScroll);
      docResizeObs.observe(document.body);
    }

    var schemeObs = new MutationObserver(function () {
      targetLight = isLightScheme() ? 1.0 : 0.0;
    });
    schemeObs.observe(document.documentElement, {
      attributes: true,
      attributeFilter: ['data-scheme']
    });

    if (window.matchMedia) {
      var schemeMq = window.matchMedia('(prefers-color-scheme: light)');
      var onScheme = function () { targetLight = isLightScheme() ? 1.0 : 0.0; };
      if (schemeMq.addEventListener) schemeMq.addEventListener('change', onScheme);
      else if (schemeMq.addListener) schemeMq.addListener(onScheme);
    }

    if (motionQuery) {
      var onMotion = function () {
        reducedMotion = Boolean(motionQuery.matches);
      };
      if (motionQuery.addEventListener) motionQuery.addEventListener('change', onMotion);
      else if (motionQuery.addListener) motionQuery.addListener(onMotion);
    }

    var contextLost = false;
    canvas.addEventListener('webglcontextlost', function (e) {
      e.preventDefault();
      contextLost = true;
      canvas.dataset.state = 'fallback';
    });
    canvas.addEventListener('webglcontextrestored', function () {
      if (buildGLResources()) {
        contextLost = false;
        resize(true);
        canvas.dataset.state = 'ready';
      }
    });

    var lastNow = performance.now();

    function renderFrame(timeSec) {
      if (contextLost) return;
      var motionVal = reducedMotion ? 0.0 : 1.0;

      // Pass 1: Volumetric Light-Marched Sky
      gl.disable(gl.BLEND);
      gl.useProgram(skyProg);
      gl.bindBuffer(gl.ARRAY_BUFFER, quadBuf);
      gl.enableVertexAttribArray(skyLoc.aPos);
      gl.vertexAttribPointer(skyLoc.aPos, 2, gl.FLOAT, false, 0, 0);

      gl.uniform2f(skyLoc.uRes, cssW, cssH);
      gl.uniform1f(skyLoc.uTime, timeSec);
      gl.uniform1f(skyLoc.uScroll, smoothScroll);
      gl.uniform1f(skyLoc.uLightMode, smoothLight);
      gl.uniform1f(skyLoc.uMotion, motionVal);

      gl.drawArrays(gl.TRIANGLES, 0, 3);

      // Pass 2: 3D Parallax Atmospheric Bokeh Particles
      gl.enable(gl.BLEND);
      gl.blendEquation(gl.FUNC_ADD);
      if (smoothLight > 0.5) {
        gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA);
      } else {
        gl.blendFunc(gl.SRC_ALPHA, gl.ONE);
      }

      gl.useProgram(ptProg);
      gl.bindBuffer(gl.ARRAY_BUFFER, ptBuf);

      var stride = 24; // 6 * 4 bytes
      gl.enableVertexAttribArray(ptLoc.aPosition);
      gl.vertexAttribPointer(ptLoc.aPosition, 3, gl.FLOAT, false, stride, 0);
      gl.enableVertexAttribArray(ptLoc.aSeed);
      gl.vertexAttribPointer(ptLoc.aSeed, 1, gl.FLOAT, false, stride, 12);
      gl.enableVertexAttribArray(ptLoc.aSize);
      gl.vertexAttribPointer(ptLoc.aSize, 1, gl.FLOAT, false, stride, 16);
      gl.enableVertexAttribArray(ptLoc.aSpeed);
      gl.vertexAttribPointer(ptLoc.aSpeed, 1, gl.FLOAT, false, stride, 20);

      gl.uniformMatrix4fv(ptLoc.uProj, false, projMatrix);
      gl.uniform1f(ptLoc.uTime, timeSec);
      gl.uniform1f(ptLoc.uScroll, smoothScroll);
      gl.uniform1f(ptLoc.uLightMode, smoothLight);
      gl.uniform1f(ptLoc.uMotion, motionVal);
      gl.uniform2f(ptLoc.uWindOffset, windOffsetX, windOffsetY);
      gl.uniform1f(ptLoc.uViewportHeight, cssH);
      gl.uniform1f(ptLoc.uPixelRatio, dpr);

      gl.drawArrays(gl.POINTS, 0, particleCount);

      gl.disableVertexAttribArray(ptLoc.aSeed);
      gl.disableVertexAttribArray(ptLoc.aSize);
      gl.disableVertexAttribArray(ptLoc.aSpeed);
    }

    function animate(now) {
      requestAnimationFrame(animate);
      if (document.hidden || contextLost) {
        lastNow = now;
        return;
      }
      var dt = Math.min((now - lastNow) / 1000, 0.05);
      lastNow = now;

      var scrollLerp = reducedMotion ? 1.0 : clamp(dt * 6.5, 0, 1);
      smoothScroll = lerp(smoothScroll, targetScroll, scrollLerp);
      smoothLight  = lerp(smoothLight, targetLight, clamp(dt * 6.0, 0, 1));

      if (!reducedMotion) {
        var wind = evalWindVelocity(smoothScroll);
        windOffsetX += wind.vx * dt;
        windOffsetY += wind.vy * dt;
      }

      renderFrame(now * 0.001);
    }

    renderFrame(lastNow * 0.001);
    canvas.dataset.state = 'ready';
    requestAnimationFrame(animate);
  }

  initFuelSky();
})();
