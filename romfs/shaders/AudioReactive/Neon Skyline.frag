// Neon Skyline - a synthwave city at night, skyscrapers that rise and fall with the music
// Three layers of towers: each tower follows its own frequency, so the skyline dances.
// Windows flicker with the treble, the neon moon pulses with the bass, and the wet street mirrors it all.
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

// ---- audio tuning ----
#define GAIN 2.0
#define CURVE 0.75
#define YH 0.25       // horizon height (the street is below it)

float spec(float x) { return texture2D(iChannel1, vec2(clamp(x, 0.0, 0.99), 0.0)).r; }
float lvl(float x) { return pow(clamp(spec(x) * GAIN, 0.0, 1.0), CURVE); }

float getBass() {
    float s = 0.0;
    for (int i = 0; i < 5; i++) s += spec(float(i) / 50.0);
    return pow(clamp(s * 0.2 * GAIN, 0.0, 1.0), CURVE);
}
float getTreble() {
    float s = 0.0;
    for (int i = 0; i < 6; i++) s += spec(0.5 + float(i) * 0.08);
    return pow(clamp(s / 6.0 * GAIN, 0.0, 1.0), CURVE);
}

float hash11(float n) { return fract(sin(n * 127.1) * 43758.5453); }
float hash21(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }

vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

// window colours: cyan, magenta, yellow
vec3 windowCol(float r) {
    vec3 c = vec3(0.0, 0.95, 1.0);
    c = mix(c, vec3(1.0, 0.10, 0.75), step(0.34, r));
    c = mix(c, vec3(1.0, 0.85, 0.15), step(0.67, r));
    return c;
}

// the sky + city above the horizon; uv.y >= YH
vec3 scene(vec2 uv, float asp, float t, float bass, float treble) {
    float h = (uv.y - YH) / (1.0 - YH);

    // sunset sky: orange at the horizon, through hot pink and violet, to deep indigo
    vec3 col = mix(vec3(1.0, 0.45, 0.10) * 0.85, vec3(0.9, 0.05, 0.55) * 0.75, smoothstep(0.0, 0.28, h));
    col = mix(col, vec3(0.30, 0.0, 0.60) * 0.55, smoothstep(0.20, 0.62, h));
    col = mix(col, vec3(0.01, 0.0, 0.08), smoothstep(0.55, 1.0, h));

    // stars
    vec2 sp = vec2(uv.x * 40.0 * asp * 0.5, h * 26.0);
    float sr = hash21(floor(sp));
    col += vec3(0.8, 0.9, 1.0) * step(0.96, sr) * smoothstep(0.28, 0.0, length(fract(sp) - 0.5))
         * smoothstep(0.35, 0.8, h) * (0.4 + 0.6 * sin(t * 2.0 + sr * 50.0)) * (0.6 + treble);

    // neon moon with a halo that pulses on the bass
    vec2 mc = vec2(0.72, YH + 0.50 * (1.0 - YH));
    float mr = 0.125 * (1.0 + bass * 0.06);
    float md = length(vec2((uv.x - mc.x) * asp, uv.y - mc.y));
    vec3 moon = mix(vec3(1.0, 0.15, 0.65), vec3(1.0, 0.90, 0.35), clamp((uv.y - mc.y) / mr * 0.5 + 0.5, 0.0, 1.0));
    col += vec3(1.0, 0.2, 0.7) * exp(-max(md - mr, 0.0) * 7.0) * (0.20 + bass * 0.5);
    col = mix(col, moon, smoothstep(mr, mr - 0.004, md));
    col += vec3(0.0, 0.9, 1.0) * smoothstep(0.006, 0.0, abs(md - mr * 1.18)) * 0.6;   // cyan ring

    // three layers of towers, far to near
    for (int l = 0; l < 3; l++) {
        float fl = float(l);
        float N = 26.0 - 8.0 * fl;                    // far towers are narrow, near ones wide
        float off = fl * 3.7;
        float xs = uv.x * N + off;
        float id = floor(xs);
        float fx = fract(xs);
        float xc = (id + 0.5 - off) / N;              // this tower's position across the screen
        float u = abs(xc * 2.0 - 1.0);                // mirrored: bass in the middle

        float level = clamp(lvl(0.01 + 0.65 * u * u) * (1.0 + 0.9 * u), 0.0, 1.0);
        float rnd = hash11(id * 7.1 + fl * 13.0);
        float top = 0.12 + 0.18 * rnd + (0.26 + 0.09 * fl) * level;       // height above the horizon, 0..1

        float inX = step(0.06, fx) * step(fx, 0.94);
        float inside = inX * step(h, top);

        vec3 bcol = mix(vec3(0.06, 0.0, 0.14), vec3(0.015, 0.0, 0.04), fl * 0.5);

        // windows
        float cols = 3.0 + fl;
        float rows = 40.0 - 8.0 * fl;
        vec2 wc = vec2(fx * cols, h * rows);
        vec2 wcell = floor(wc);
        vec2 wfr = fract(wc);
        float wr = hash21(wcell + id * 3.3 + fl * 9.0);
        float lit = step(0.58 - 0.30 * level, wr);
        float rect = step(0.22, wfr.x) * step(wfr.x, 0.78) * step(0.25, wfr.y) * step(wfr.y, 0.75);
        float flick = 0.7 + 0.3 * sin(t * (1.0 + wr * 4.0) + wr * 40.0);
        bcol += windowCol(hash21(wcell + 5.5 + id)) * lit * rect * flick * (0.45 + 0.9 * level + treble * 0.5) * (0.55 + 0.22 * fl);

        // neon outline: roof line and the two sides
        vec3 ec = (l == 1) ? vec3(0.0, 0.95, 1.0) : vec3(1.0, 0.10, 0.75);
        float roof = smoothstep(0.012, 0.0, abs(h - top)) * inX;
        float side = (smoothstep(0.02, 0.0, abs(fx - 0.06)) + smoothstep(0.02, 0.0, abs(fx - 0.94))) * step(h, top);
        bcol += ec * (roof + side * 0.6) * (0.5 + level * 1.7);

        // blinking aircraft light on the tallest towers
        float beacon = step(0.9, rnd) * smoothstep(0.03, 0.0, length(vec2((fx - 0.5) * 0.5, h - top - 0.02))) * step(0.5, sin(t * 3.0 + id));
        bcol += vec3(1.0, 0.1, 0.1) * beacon * 1.5 * (1.0 - inside);

        col = mix(col, bcol, inside);
        col += vec3(1.0, 0.2, 0.7) * beacon * 1.2 * (1.0 - inside);
    }
    return col;
}

void main() {
    float asp = iResolution.x / iResolution.y;
    vec2 uv = vUV;
    float t = iTime;
    float bass = getBass();
    float treble = getTreble();

    vec3 col;
    if (uv.y >= YH) {
        col = scene(uv, asp, t, bass, treble);
    } else {
        // wet street: a rippled, faded mirror of the city
        float dy = YH - uv.y;
        float rx = 0.004 * sin(uv.y * 150.0 + t * 2.0 + uv.x * 30.0) * (0.4 + dy * 4.0);
        vec3 refl = scene(vec2(uv.x + rx, YH + dy), asp, t, bass, treble);
        col = refl * (0.60 * exp(-dy * 4.0)) + vec3(0.03, 0.0, 0.08) * (1.0 - exp(-dy * 6.0));

        // car light streaks racing along three lanes
        for (int k = 0; k < 3; k++) {
            float fk = float(k);
            float yk = YH - 0.05 - 0.055 * fk;
            float dir = mod(fk, 2.0) * 2.0 - 1.0;
            float dash = smoothstep(0.80, 1.0, 0.5 + 0.5 * sin(uv.x * (7.0 + fk * 3.0) + dir * t * (2.2 + fk * 0.8) + fk * 2.0));
            vec3 lc = (dir > 0.0) ? vec3(1.0, 0.9, 0.7) : vec3(1.0, 0.15, 0.2);
            col += lc * dash * exp(-abs(uv.y - yk) * 150.0) * (0.35 + bass * 0.6);
        }
    }

    // glowing horizon line
    col += vec3(1.0, 0.25, 0.7) * exp(-abs(uv.y - YH) * 120.0) * (0.35 + bass * 0.6);

    col *= 1.0 - 0.25 * dot(uv - 0.5, uv - 0.5) * 4.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.25), 1.0);
}
