// Funk Sunburst - a groovy 70s poster: a pulsing sun, wavy rainbow rings and rotating rays
// The six colours of the rainbow rings are tied to six slices of the spectrum, so each colour brightens
// when its part of the music plays. Bass pulses the sun and makes the rings wobble.
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

// ---- audio tuning ----
#define GAIN 2.0
#define CURVE 0.75
#define TAU 6.28318530718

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

vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

// six rainbow colours: hot pink, orange, yellow, green, cyan, violet
vec3 pal6(float k) {
    return neon(0.93 + mod(k, 6.0) * 0.165);
}

void main() {
    float asp = iResolution.x / iResolution.y;
    vec2 p = (vUV - 0.5) * 2.0;
    p.x *= asp;
    float t = iTime;
    float bass = getBass();
    float treble = getTreble();

    float r = length(p);
    float a = atan(p.y, p.x);

    // ---------- rotating rays behind everything ----------
    float N = 20.0;
    float ra = (a + t * 0.12) / TAU * N;
    float k = floor(ra);
    float rayOn = mod(k, 2.0);
    vec3 col = vec3(0.07, 0.0, 0.14);
    col += pal6(k * 0.5) * rayOn * (0.16 + treble * 0.30) * (0.55 + 0.45 * exp(-r * 0.5));

    // ---------- wavy rainbow rings ----------
    float rw = r + 0.030 * sin(a * 6.0 + t * 1.5) * (0.5 + bass) + 0.014 * sin(a * 11.0 - t * 2.2);
    float s = rw * 4.8 - t * 0.30;
    float idx = floor(s);
    float f = fract(s);
    float ci = mod(idx, 6.0);

    float band = clamp(lvl(0.012 + 0.50 * (ci / 5.0) * (ci / 5.0)) * (1.1 + 1.5 * ci / 5.0), 0.0, 1.2);
    vec3 rc = pal6(ci);
    float mask = smoothstep(0.0, 0.06, f) * smoothstep(0.0, 0.06, 1.0 - f);         // dark separators between rings
    float zone = smoothstep(0.22, 0.27, r) * (1.0 - smoothstep(1.25, 1.95, r));      // rings only between the sun and the edge
    col = mix(col, rc * (0.38 + 1.25 * band) * mask, zone);
    col += rc * exp(-abs(f - 0.5) * 6.0) * 0.06 * zone * (0.5 + band);

    // ---------- the sun ----------
    float sr = 0.21 * (1.0 + bass * 0.10);
    vec3 sun = mix(vec3(1.0, 0.15, 0.55), vec3(1.0, 0.92, 0.35), clamp(1.0 - r / sr, 0.0, 1.0));
    col += vec3(1.0, 0.35, 0.55) * exp(-max(r - sr, 0.0) * 7.0) * (0.35 + bass * 0.8);
    col = mix(col, sun * 1.25, smoothstep(sr, sr - 0.006, r));

    col *= 1.0 - 0.22 * dot(vUV - 0.5, vUV - 0.5) * 4.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.25), 1.0);
}
