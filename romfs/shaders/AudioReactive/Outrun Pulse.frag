// Outrun Pulse - synthwave sunset, spectrum mountains, neon grid floor
// Bass swells the sun and floods the grid, mids/treble light the lines and stars
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel0; // waveform
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

float spec(float x) {
    return texture2D(iChannel1, vec2(clamp(x, 0.0, 0.99), 0.0)).r;
}

float getBass() {
    float s = 0.0;
    for (int i = 0; i < 5; i++) s += spec(float(i) / 50.0);
    return s * 0.2;
}

float getMid() {
    float s = 0.0;
    for (int i = 0; i < 6; i++) s += spec(0.12 + float(i) * 0.06);
    return s / 6.0;
}

float getTreble() {
    float s = 0.0;
    for (int i = 0; i < 6; i++) s += spec(0.5 + float(i) * 0.08);
    return s / 6.0;
}

float hash11(float n) { return fract(sin(n * 127.1) * 43758.5453); }
float hash21(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }

void main() {
    vec2 uv = (vUV - 0.5) * 2.0;
    uv.x *= iResolution.x / iResolution.y;
    float t = iTime;

    float bass = getBass();
    float mid = getMid();
    float treble = getTreble();

    float horizon = 0.10;
    vec3 hotPink = vec3(1.0, 0.05, 0.55);
    vec3 cyan    = vec3(0.0, 0.95, 1.0);
    vec3 orange  = vec3(1.0, 0.45, 0.0);
    vec3 yellow  = vec3(1.0, 0.95, 0.1);
    vec3 violet  = vec3(0.35, 0.0, 0.9);

    vec3 col = vec3(0.0);

    if (uv.y > horizon) {
        // ---------- SKY ----------
        float h = (uv.y - horizon) / (1.0 - horizon);
        col = mix(orange * 0.9, hotPink * 0.6, smoothstep(0.0, 0.35, h));
        col = mix(col, violet * 0.35, smoothstep(0.25, 0.8, h));
        col = mix(col, vec3(0.01, 0.0, 0.06), smoothstep(0.7, 1.0, h));

        // stars
        vec2 sp = uv * vec2(34.0, 22.0);
        vec2 sid = floor(sp);
        vec2 sf = fract(sp) - 0.5;
        float rnd = hash21(sid);
        float star = step(0.93, rnd) * smoothstep(0.18, 0.0, length(sf));
        float tw = 0.5 + 0.5 * sin(t * (2.0 + rnd * 6.0) + rnd * 40.0);
        col += vec3(0.8, 0.9, 1.0) * star * (0.3 + tw * 0.5 + treble * 1.5) * smoothstep(0.25, 0.7, h);

        // sun
        float R = 0.40 * (1.0 + bass * 0.18);
        vec2 sc = vec2(0.0, horizon + R * 0.85);
        vec2 q = uv - sc;
        float dSun = length(q);
        float k = (q.y + R) / (2.0 * R); // 0 bottom .. 1 top
        vec3 sunCol = mix(hotPink, yellow, smoothstep(0.1, 0.85, k));
        sunCol = mix(sunCol, vec3(1.0, 1.0, 0.85), smoothstep(0.85, 1.0, k) * 0.5);
        float disc = smoothstep(R, R - 0.012, dSun);

        // scrolling slats cut out of the lower half
        float band = fract(k * 11.0 - t * 0.35);
        float thick = clamp(0.70 - k * 1.15, 0.0, 0.65) * (1.0 + bass * 0.2);
        float slat = smoothstep(thick - 0.03, thick + 0.03, band);
        float lowerHalf = smoothstep(0.62, 0.52, k);
        float sunMask = disc * mix(1.0, slat, lowerHalf);

        // halo
        float halo = exp(-max(dSun - R, 0.0) * 5.0);
        col += mix(hotPink, orange, 0.4) * halo * (0.35 + bass * 0.9);
        col = mix(col, vec3(0.22, 0.0, 0.28), disc - sunMask); // dark slats
        col = mix(col, sunCol * (1.2 + bass * 0.5), sunMask);

        // spectrum mountains along the horizon (mirrored, bass in the middle)
        float m = clamp(abs(uv.x) / (iResolution.x / iResolution.y), 0.0, 1.0);
        float sv = spec(0.01 + 0.65 * m * m);
        float ridge = 0.025 + pow(sv, 0.9) * 0.30;
        ridge += 0.018 * sin(m * 40.0 + 1.3) + 0.010 * sin(m * 97.0);
        float my = uv.y - horizon;
        float mtn = smoothstep(ridge, ridge - 0.006, my);
        vec3 mtnCol = mix(vec3(0.03, 0.0, 0.08), violet * 0.25, my / max(ridge, 0.01));
        col = mix(col, mtnCol, mtn);
        float edge = smoothstep(0.012, 0.0, abs(my - ridge));
        vec3 edgeCol = mix(cyan, hotPink, m);
        col += edgeCol * edge * (0.7 + sv * 1.5);
    } else {
        // ---------- FLOOR ----------
        float d = horizon - uv.y; // distance below horizon
        float z = 1.0 / (d + 0.26);  // depth (offset keeps the far rows from collapsing into lines)
        float cell = 0.36;
        float x = (uv.x * z + sin(t * 0.35) * 1.5) / cell;
        float zz = (z + t * 1.8) / cell;

        vec3 floorCol = mix(vec3(0.10, 0.0, 0.22), vec3(0.015, 0.0, 0.06), clamp(d * 1.1, 0.0, 1.0));

        float gx = abs(fract(x) - 0.5);
        float gz = abs(fract(zz) - 0.5);
        float w = 0.05;
        float lx = smoothstep(w, 0.0, gx);
        float lz = smoothstep(w, 0.0, gz);
        float fadeX = smoothstep(0.0, 0.05, d);
        float fadeZ = smoothstep(0.0, 0.05, d);
        float fade = fadeZ;
        float line = max(lx * fadeX, lz * fadeZ);
        float glow = (smoothstep(w * 4.0, 0.0, gx) * fadeX + smoothstep(w * 4.0, 0.0, gz) * fadeZ) * 0.10;

        vec3 lineCol = mix(cyan, hotPink, smoothstep(0.0, 0.7, d));
        // a band of light that races up the grid
        float pulse = smoothstep(0.30, 0.0, abs(fract(z * 0.12 - t * 0.35) - 0.5) - 0.20);
        col = floorCol;
        col += lineCol * (line * (0.75 + treble * 1.5 + bass * 1.3) + glow * (0.5 + bass * 2.0 + mid * 1.0));
        col += violet * pulse * (0.10 + bass * 0.7) * fade;
    }

    // horizon bloom
    float hz = exp(-abs(uv.y - horizon) * 14.0);
    col += mix(hotPink, orange, 0.5) * hz * (0.35 + bass * 0.9);

    // vignette + soft tonemap
    col *= 1.0 - 0.28 * dot(uv * 0.55, uv * 0.55);
    col = col / (1.0 + col * 0.35);
    gl_FragColor = vec4(col, 1.0);
}
