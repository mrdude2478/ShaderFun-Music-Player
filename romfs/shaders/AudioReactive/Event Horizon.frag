// Event Horizon - a black hole with a lensed starfield, glowing accretion disk and polar jets
// Bass heats the disk and swells the glow, mids drive the jets, treble flares the photon ring and the stars.
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

// ---- audio tuning ----
#define GAIN 2.0     // sensitivity: raise if it's too calm, lower if it's always maxed
#define CURVE 0.75   // below 1.0 lifts quiet sounds

float spec(float x) { return texture2D(iChannel1, vec2(clamp(x, 0.0, 0.99), 0.0)).r; }
float shape(float s) { return pow(clamp(s * GAIN, 0.0, 1.0), CURVE); }

float getBass() {
    float s = 0.0;
    for (int i = 0; i < 5; i++) s += spec(float(i) / 50.0);
    return shape(s * 0.2);
}
float getMid() {
    float s = 0.0;
    for (int i = 0; i < 6; i++) s += spec(0.12 + float(i) * 0.06);
    return shape(s / 6.0);
}
float getTreble() {
    float s = 0.0;
    for (int i = 0; i < 6; i++) s += spec(0.5 + float(i) * 0.08);
    return shape(s / 6.0);
}

float hash21(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }

vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

vec3 tanh3(vec3 x) {
    vec3 e = exp(-2.0 * abs(x));
    return sign(x) * (1.0 - e) / (1.0 + e);
}

// colour of the hot gas: white-gold at the inner edge, through orange and magenta to violet
vec3 gas(float x) {
    vec3 c = mix(vec3(1.0, 0.95, 0.75), vec3(1.0, 0.45, 0.05), smoothstep(0.0, 0.25, x));
    c = mix(c, vec3(1.0, 0.05, 0.55), smoothstep(0.2, 0.55, x));
    c = mix(c, vec3(0.35, 0.10, 1.0), smoothstep(0.5, 1.0, x));
    return c;
}

void main() {
    float asp = iResolution.x / iResolution.y;
    vec2 p = (vUV - 0.5) * 2.0;
    p.x *= asp;
    p *= 0.80;                       // zoom in so the system fills more of the screen
    float t = iTime;

    float bass = getBass();
    float mid = getMid();
    float treble = getTreble();

    float r = length(p);
    float Rs = 0.17 * (1.0 + bass * 0.05);

    // ---------- lensed background ----------
    vec2 b = p * (1.0 - 0.07 / (r * r + 0.03));      // gravity bends the sky toward the hole
    float ra = t * 0.01;
    b = mat2(cos(ra), -sin(ra), sin(ra), cos(ra)) * b;

    vec3 col = vec3(0.005, 0.0, 0.02);
    float neb = 0.5 + 0.5 * sin(b.x * 1.7 + 1.3 * sin(b.y * 2.1 + t * 0.05));
    col += neon(0.72 + neb * 0.2) * 0.06 * neb;

    vec2 sp = b * 26.0;
    float sh = hash21(floor(sp));
    float star = step(0.965, sh) * smoothstep(0.32, 0.0, length(fract(sp) - 0.5));
    star *= 0.55 + 0.45 * sin(t * (1.0 + sh * 5.0) + sh * 60.0);
    col += mix(vec3(1.0), neon(sh * 7.0), 0.5) * star * (0.7 + treble * 2.0);

    // bass bloom + polar jets sit behind the hole
    float ay = abs(p.y);
    float jet = exp(-abs(p.x) * (14.0 / (0.25 + ay))) * smoothstep(Rs * 0.9, Rs * 1.6, ay) * exp(-ay * 1.1);
    jet *= 0.55 + 0.45 * sin(ay * 26.0 - t * 9.0);
    col += mix(vec3(0.2, 0.6, 1.0), vec3(0.7, 0.2, 1.0), ay) * jet * (0.12 + mid * 1.3);
    col += gas(0.1) * exp(-r * 2.6) * bass * 0.30;

    // the shadow hides everything behind the hole: it stays truly black
    col *= smoothstep(Rs * 0.97, Rs * 1.0, r);

    // ---------- lensed image of the disk bending over the top and under the bottom ----------
    float rr = r / Rs;
    float dop = 1.0 + 0.55 * (-p.x) / (abs(p.x) + 0.45);          // approaching side is brighter
    float tb = pow(abs(p.y) / (r + 0.001), 1.3);
    float aw = smoothstep(1.02, 1.10, rr) * (1.0 - smoothstep(1.35, 2.4, rr));
    float aa = atan(p.y, p.x);
    float asw = 0.72 + 0.28 * sin(aa * 3.0 + rr * 8.0 - t * 0.6);
    col += gas((rr - 1.0) * 0.40) * aw * (0.20 + 0.80 * tb) * dop * asw * (0.9 + bass * 1.6) * (1.4 / rr);

    // photon ring
    float pr = (r - Rs * 1.05) / 0.008;
    col += vec3(1.0, 0.92, 0.75) * exp(-pr * pr) * (0.8 + treble * 2.2);

    // ---------- accretion disk (a thin, tilted ring of gas) ----------
    vec2 d = vec2(p.x, p.y / 0.26);
    float rd = length(d);
    float x = (rd - 0.22) / 1.1;
    float ang = atan(d.y, d.x);
    float inner = smoothstep(0.20, 0.27, rd);
    float outer = 1.0 - smoothstep(0.95, 1.45, rd);
    // soft, churning bands (bounded warps, so nothing winds up over time)
    float swirl = 0.62 + 0.38 * sin(rd * 8.0 + 1.8 * sin(ang * 2.0 + rd * 2.5 - t * 0.5)
                                    + 1.5 * sin(ang * 3.0 + 2.0 * sin(t * 0.2 + rd * 2.0)));
    swirl *= 0.82 + 0.18 * sin(ang * 17.0 - t * 1.6 + rd * 5.0);   // fine streaks along the orbit
    float dens = 1.0 / (rd * 1.2 + 0.25);
    vec3 disk = gas(x) * dens * swirl * dop * (0.45 + bass * 1.4 + mid * 0.4) * inner * outer;
    float hidden = step(0.0, d.y) * (1.0 - step(Rs, r));            // the back of the disk is hidden by the hole
    col += disk * (1.0 - hidden);

    col = tanh3(col * 1.05);
    col *= 1.0 - 0.22 * dot(vUV - 0.5, vUV - 0.5) * 4.0;
    gl_FragColor = vec4(col, 1.0);
}
