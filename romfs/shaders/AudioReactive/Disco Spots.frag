// Disco Spots - standing inside a mirror-ball room
// Rings of square light spots circle you, each ring turning the opposite way to its neighbour.
// Each ring listens to its own slice of the spectrum (bass in the middle, treble at the edge),
// and the spots flash and glitter with the music.
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

// ---- audio tuning ----
#define GAIN 4.0
#define CURVE 0.75
#define TAU 6.28318530718
#define K 7.0         // number of rings per unit of radius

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

float hash21(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }

vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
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

    vec3 col = mix(vec3(0.04, 0.0, 0.10), vec3(0.0, 0.0, 0.03), clamp(r * 0.5, 0.0, 1.0));
    col += vec3(0.5, 0.0, 0.6) * exp(-r * 2.2) * (0.10 + bass * 0.30);

    // which ring is this pixel in, and which spot on that ring
    float rc = r * K;
    float ri = floor(rc);
    float rf = fract(rc) - 0.5;
    float rmid = (ri + 0.5) / K;
    float n = max(floor(TAU * rmid * K), 6.0);                  // spots on this ring (a whole number, so the ring closes)
    float dirn = mod(ri, 2.0) * 2.0 - 1.0;
    float rot = t * (0.18 + 0.025 * ri) * dirn;
    float ac = (a + rot) / TAU * n;
    float ai = mod(floor(ac), n);                                // wraps cleanly where the angle jumps from +pi to -pi
    float af = fract(ac) - 0.5;

    float cs = TAU * rmid / n;                                  // spot spacing along the ring
    float dx = af * cs;
    float dy = rf / K;
    float h = hash21(vec2(ai, ri));

    // this ring's frequency (with a little spread between spots)
    float q = clamp(ri / 14.0 + (h - 0.5) * 0.10 - cos(bass/2.0), 0.0, 1.0 + cos(bass));
    float level = clamp(lvl(0.01 + 0.60 * q * q) * (1.0 + 1.0 * q), 0.0, 1.2);

    // a rounded square mirror tile
    float sz = 0.40 * min(cs, 1.0 / K);
    float d = mix(max(abs(dx), abs(dy)), length(vec2(dx, dy)), 0.30);
    float spot = smoothstep(sz, sz * 0.70, d);
    float halo = exp(-d / sz * 1.8) * 0.35;

    float lit = step(0.18, h);
    float flick = 0.70 + 0.30 * sin(t * (1.0 + h * 3.0) + h * 40.0);
    vec3 c = neon(0.88 + ri * 0.05 + h * 0.18 + t * 0.02);
    float bright = 0.07 + 1.7 * level;
    col += c * (spot * 0.95 + halo) * bright * flick * lit;

    // glitter on the brightest spots
    float glitter = pow(max(0.0, sin(t * (2.0 + h * 5.0) + h * 70.0)), 30.0) * level * (0.5 + treble * 2.0);
    col += vec3(1.0) * glitter * spot * lit;

    // heart of the room
    col += vec3(1.0, 0.5, 0.9) * exp(-r * 9.0) * (0.3 + bass * 1.2);

    col *= 1.0 - 0.20 * dot(vUV - 0.5, vUV - 0.5) * 4.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.30), 1.0);
}
