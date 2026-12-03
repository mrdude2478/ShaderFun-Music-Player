// Neon Fireworks - rockets and bursts over a city skyline
// Five launch pads, each tied to its own frequency band: louder band = bigger, brighter burst.
// Treble makes the sparks glitter. (Bursts are on a timer, the music sets their size and brightness.)
precision highp float;
//!scroller off
//!audio off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

// ---- audio tuning ----
#define GAIN 2.0
#define CURVE 0.75
#define TAU 6.28318530718
#define PI 3.14159265359
#define NSP 56.0   // sparks per burst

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

// cheap hashes without sin()
float hash11(float n) {
    float h = fract(n * 0.1031);
    h *= h + 33.33;
    h *= h + h;
    return fract(h);
}
float hash21(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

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

    // night sky with a faint glow near the city
    vec3 col = mix(vec3(0.02, 0.0, 0.07), vec3(0.0, 0.0, 0.025), vUV.y);
    col += vec3(0.16, 0.03, 0.20) * exp(-(p.y + 1.0) * 2.2) * (0.5 + bass * 0.5);

    for (int b = 0; b < 5; b++) {
        float fb = float(b);
        float T = 3.2 + hash11(fb * 3.3) * 1.6;
        float tt = t + fb * 1.9;
        float cyc = floor(tt / T);
        float age = tt - cyc * T;
        float seed = cyc * 13.7 + fb * 5.1;

        vec2 c = vec2((hash11(seed) * 2.0 - 1.0) * 0.75 * asp, 0.05 + hash11(seed + 1.0) * 0.6);
        float band = lvl(0.015 + 0.5 * (fb / 4.0) * (fb / 4.0)) * (1.0 + 0.25 * fb);
        band = clamp(band, 0.0, 1.2);
        float hue = hash11(seed + 2.0);
        vec3 c1 = neon(hue);
        vec3 c2 = neon(hue + 0.45);

        float launch = 0.7;
        if (age < launch) {
            // rocket climbing from the street
            float u = age / launch;
            float yy = mix(-1.05, c.y, 1.0 - (1.0 - u) * (1.0 - u));
            vec2 rp = vec2(c.x + sin(u * 9.0) * 0.015, yy);
            vec2 q = p - rp;
            col += vec3(1.0, 0.85, 0.6) * 0.0012 / (dot(q, q) + 0.0006);
            col += vec3(1.0, 0.6, 0.3) * exp(-abs(q.x) * 160.0) * step(q.y, 0.0) * exp(q.y * 7.0) * 0.5;
        } else {
            float ea = age - launch;
            float life = exp(-ea * 0.70);
            float speed = 0.42 + band * 0.40;
            float rad = speed * (1.0 - exp(-3.0 * ea));
            float sag = 0.16 * ea * ea;                        // gravity pulls the sparks down

            // a spark's previous position, a few frames back, gives it a streak
            float ea2 = max(ea - 0.07, 0.0);
            float rad2 = speed * (1.0 - exp(-3.0 * ea2));
            float sag2 = 0.16 * ea2 * ea2;

            // gravity drops every spark by the same amount, so all sparks share one moving centre:
            // a pixel only needs the 3 sparks nearest to it in angle
            float dc = length(p - c);
            if (dc < rad + sag + 0.12) {
                vec2 cc = c - vec2(0.0, sag);
                vec2 cc2 = c - vec2(0.0, sag2);
                vec2 q = p - cc;
                float sec = floor((atan(q.y, q.x) + PI) * (NSP / TAU));
                for (int k = -1; k <= 1; k++) {
                    float jj = mod(sec + float(k) + NSP, NSP);
                    float angj = (jj + 0.5 + 0.7 * (hash11(jj + seed) - 0.5)) * (TAU / NSP) - PI;
                    vec2 dir = vec2(cos(angj), sin(angj));
                    float jit = 0.35 + 0.65 * hash11(jj * 1.7 + seed + 3.0);
                    vec2 a = cc + dir * rad * jit;
                    vec2 b2 = cc2 + dir * rad2 * jit;
                    vec2 pa = p - b2;
                    vec2 ba = a - b2;
                    float hh = clamp(dot(pa, ba) / max(dot(ba, ba), 0.000001), 0.0, 1.0);
                    vec2 dd = pa - ba * hh;
                    float u2 = 1.0 + dot(dd, dd) * 4200.0;
                    float glow = 1.0 / (u2 * u2);
                    float tw = 0.65 + 0.35 * abs(fract(ea * (5.0 + treble * 6.0) + jj * 0.37) * 2.0 - 1.0);
                    vec3 sc = mix(c1, c2, mod(jj, 2.0));
                    col += (sc + 0.30 * glow) * glow * life * (1.3 + band * 2.2) * tw;
                }
            }
            // soft light cast by the burst, and a flash at the moment of the burst
            col += c1 * exp(-dc * 3.2) * life * 0.10 * (0.4 + band);
            col += vec3(1.0, 0.95, 0.9) * exp(-ea * 9.0) * exp(-dc * 4.5) * (0.4 + band) * 0.8;
        }
    }

    // city skyline silhouette with lit windows
    float sx = p.x / asp * 0.5 + 0.5;
    float bx = floor(sx * 18.0);
    float top = -0.90 + 0.11 * hash11(bx * 3.7) + 0.08 * hash11(bx * 11.3 + 1.0);
    float inB = step(p.y, top);
    col = mix(col, vec3(0.0, 0.0, 0.012), inB);
    if (inB > 0.5) {
        vec2 wc = vec2(sx * 54.0, (p.y + 1.0) * 28.0);
        float win = step(0.74, hash21(floor(wc) + bx)) * step(0.2, fract(wc.x)) * step(fract(wc.x), 0.8) * step(0.25, fract(wc.y)) * step(fract(wc.y), 0.75);
        col += mix(vec3(1.0, 0.8, 0.4), vec3(0.4, 0.9, 1.0), hash21(floor(wc))) * win * 0.35;
    }

    col *= 1.0 - 0.20 * dot(vUV - 0.5, vUV - 0.5) * 4.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.30), 1.0);
}
