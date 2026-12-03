// Disco Ball - a mirror ball in a dark club
// Every mirror tile listens to its own frequency and flashes in neon, while coloured light fans
// sweep the room. Bass makes the whole ball pulse and the fans swell, treble makes the tiles glitter.
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

// ---- audio tuning ----
#define GAIN 2.0     // sensitivity: raise if it's too calm, lower if it's always maxed
#define CURVE 0.75   // below 1.0 lifts quiet sounds
#define PI 3.14159265359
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

float hash21(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
vec2 hash22(vec2 p) {
    p = vec2(dot(p, vec2(127.1, 311.7)), dot(p, vec2(269.5, 183.3)));
    return fract(sin(p) * 43758.5453);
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

    vec2 bc = vec2(0.0, -0.02);
    float R = 0.74 * (1.0 + bass * 0.035);
    vec2 d = p - bc;
    float dist = length(d);
    float ang = atan(d.y, d.x);

    // ---------- the room ----------
    vec3 col = mix(vec3(0.03, 0.0, 0.09), vec3(0.0, 0.0, 0.03), vUV.y);

    // light fans sweeping out of the ball
    float fanA = pow(abs(sin(ang * 7.0 + t * 0.6)), 18.0);
    float fanB = pow(abs(sin(ang * 5.0 - t * 0.45 + 1.0)), 22.0);
    col += neon(0.85 + t * 0.03) * fanA * exp(-dist * 0.8) * (0.12 + treble * 0.9);
    col += neon(0.50 + t * 0.03) * fanB * exp(-dist * 0.8) * (0.10 + bass * 0.9);

    // light spots drifting across the walls, each tied to its own frequency
    vec2 wq = p * 2.6 + vec2(t * 0.18, t * 0.06);
    vec2 wid = floor(wq);
    vec2 wf = fract(wq);
    vec2 wh = hash22(wid);
    float wl = lvl(0.01 + 0.6 * wh.y * wh.y) * (1.0 + 1.0 * wh.y);
    float spot = smoothstep(0.22, 0.05, length(wf - (0.5 + (wh - 0.5) * 0.4)));
    col += neon(wh.x * 1.3 + t * 0.03) * spot * step(0.45, hash21(wid + 3.3)) * (0.06 + 0.55 * clamp(wl, 0.0, 1.0));

    // chain
    col += vec3(0.7, 0.7, 0.9) * smoothstep(0.010, 0.0, abs(p.x)) * step(bc.y + R * 0.97, p.y) * 0.5;

    // ---------- the ball ----------
    vec2 q = d / R;
    float r2 = dot(q, q);
    if (r2 < 1.02) {
        float z = sqrt(max(1.0 - r2, 0.0));
        vec3 n = vec3(q, z);

        float a = t * 0.35;                                          // spin around the vertical axis
        vec3 nr = vec3(n.x * cos(a) + n.z * sin(a), n.y, -n.x * sin(a) + n.z * cos(a));
        float lon = atan(nr.x, nr.z);
        float lat = asin(clamp(nr.y, -1.0, 1.0));

        float LON = 32.0;
        float LAT = 16.0;
        vec2 tg = vec2((lon + PI) / TAU * LON, (lat + PI * 0.5) / PI * LAT);
        vec2 cid = floor(tg);
        vec2 cf = fract(tg);
        float h = hash21(cid);

        // each tile listens to one frequency (mirrored round the ball)
        float u = abs(fract(cid.x / LON * 2.0) * 2.0 - 1.0);
        float level = clamp(lvl(0.01 + 0.62 * u * u) * (1.0 + 0.9 * u), 0.0, 1.0);

        // mirror tile with a slightly random tilt, reflecting three coloured room lights
        vec3 jit = (vec3(hash21(cid + 1.7), hash21(cid + 4.3), hash21(cid + 8.9)) - 0.5) * 0.35;
        vec3 nt = normalize(n + jit);
        vec3 rf = reflect(vec3(0.0, 0.0, -1.0), nt);
        vec3 L1 = normalize(vec3(cos(t * 0.7) * 0.9, 0.5, sin(t * 0.7) * 0.9 + 0.3));
        vec3 L2 = normalize(vec3(-cos(t * 0.5 + 1.0) * 0.9, -0.3, sin(t * 0.5 + 1.0) * 0.9 + 0.3));
        vec3 L3 = normalize(vec3(0.2, 0.9, 0.5));

        vec3 base = neon(0.50 + 0.45 * h + 0.04 * sin(t * 0.2));                   // cyan -> violet -> magenta
        vec3 silver = vec3(0.55, 0.62, 0.80) * (0.10 + 0.10 * hash21(cid + 2.2));
        float lit = smoothstep(0.10, 0.60, level);
        vec3 tileCol = mix(silver, base * (0.25 + level * 1.7), lit);
        tileCol += neon(0.88) * pow(max(dot(rf, L1), 0.0), 22.0) * 1.5;
        tileCol += neon(0.50) * pow(max(dot(rf, L2), 0.0), 22.0) * 1.5;
        tileCol += vec3(1.0) * pow(max(dot(rf, L3), 0.0), 40.0) * 0.9;

        float spark = pow(max(0.0, sin(t * (2.0 + h * 4.0) + h * 60.0)), 24.0) * (0.35 + treble * 2.2);
        tileCol += vec3(1.0) * spark;

        tileCol *= 0.45 + 0.55 * z;                                  // darker toward the rim

        vec2 gm = smoothstep(0.0, 0.10, cf) * smoothstep(0.0, 0.10, 1.0 - cf);   // dark grout lines
        tileCol *= gm.x * gm.y;

        float edge = smoothstep(1.0, 0.985, r2);
        col = mix(col, tileCol, edge);
    }

    // glow around the ball
    col += neon(0.87 + t * 0.03) * exp(-max(sqrt(r2) - 1.0, 0.0) * 5.0) * step(1.0, r2) * 0.22 * (0.4 + bass);

    col *= 1.0 - 0.25 * dot(vUV - 0.5, vUV - 0.5) * 4.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.30), 1.0);
}
