// Ferrofluid - liquid black metal that grows spikes to the music
// The ring of spikes follows the spectrum (mirrored, bass at the top and bottom).
// Lit like a chrome surface: neon reflections slide across it as the colours drift.
// Upgraded background: rotating rays, rainbow halo, sparkle dust, floor light pool.
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

// ---- audio tuning ----
#define GAIN 3.2
#define CURVE 0.60
#define TAU 6.28318530718
#define NSPK 24.0   // number of spikes

float spec(float x) { return texture2D(iChannel1, vec2(clamp(x, 0.0, 0.99), 0.0)).r; }
float lvl(float x) { return pow(clamp(spec(x) * GAIN, 0.0, 1.0), CURVE); }

float getBass() {
    float s = 0.0;
    for (int i = 0; i < 5; i++) s += spec(float(i) / 50.0);
    return pow(clamp(s * 0.2 * GAIN, 0.0, 1.0), CURVE);
}

vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

// radius of the fluid's edge in the direction of p (spikes grow with the spectrum)
float radiusAt(vec2 p, float R0, float spin) {
    float a = atan(p.y, p.x);
    float u = abs(fract(a * (2.0 / TAU)) * 2.0 - 1.0);
    float A = lvl(0.01 + 0.62 * u * u) * (1.0 + 0.8 * u);
    float tri = 1.0 - abs(fract((a + spin) * (NSPK / TAU)) * 2.0 - 1.0);
    float spk = pow(tri, 1.6);
    return R0 + spk * (0.03 + A * 0.40);
}

// what the metal reflects: black where it faces us, blue-to-magenta glow where it tilts away
vec3 env(vec3 rf, float t) {
    float graz = clamp((1.0 - rf.z) * 0.5, 0.0, 1.0);
    float az = atan(rf.y, rf.x);
    float hue = 0.56 + 0.34 * (0.5 + 0.5 * sin(az + t * 0.25));
    return neon(hue) * pow(graz, 1.6) * 1.7;
}

void main() {
    float asp = iResolution.x / iResolution.y;
    vec2 p = (vUV - 0.5) * 2.0;
    p.x *= asp;
    float t = iTime;
    float bass = getBass();

    float R0 = 0.33 + bass * 0.06;
    float spin = t * 0.08;

    float r = length(p);
    float a = atan(p.y, p.x);

    // ============================================================
    // UPGRADED BACKGROUND
    // ============================================================
    vec3 col = vec3(0.012, 0.0, 0.035);
    
    // rotating light rays (8 beams sweeping around like a beacon)
    float rayAngle = atan(p.y, p.x) + t * 0.3;
    float rays = pow(abs(sin(rayAngle * 4.0)), 12.0);
    rays *= exp(-r * 1.2) * (0.4 + bass * 0.6);
    col += neon(0.85 + t * 0.05) * rays * 0.18;
    
    // slow rotating rainbow halo around the fluid
    float haloRing = exp(-abs(r - R0 - 0.15) * 18.0);
    float haloHue = 0.5 + 0.5 * sin(atan(p.y, p.x) * 2.0 + t * 0.5);
    col += neon(haloHue + t * 0.02) * haloRing * 0.25 * (0.5 + bass);
    
    // sparkle dust particles drifting and twinkling
    vec2 sp = p * 6.0 + vec2(sin(t * 0.3), cos(t * 0.4)) * 0.5;
    vec2 spId = floor(sp);
    vec2 spF = fract(sp) - 0.5;
    float spHash = fract(sin(dot(spId, vec2(127.1, 311.7))) * 43758.5453);
    float spDist = length(spF);
    float sparkle = smoothstep(0.06, 0.0, spDist) * step(0.7, spHash);
    sparkle *= 0.5 + 0.5 * sin(t * 3.0 + spHash * 20.0);
    col += neon(spHash + t * 0.05) * sparkle * 0.6 * (0.4 + bass * 0.6);
    
    // floor light pool (soft ellipse below the fluid)
    vec2 floorP = vec2(p.x, p.y + 0.6);
    float floorGlow = exp(-dot(floorP * vec2(1.0, 2.5), floorP * vec2(1.0, 2.5)) * 3.0);
    col += neon(0.55 + t * 0.04) * floorGlow * 0.20 * (0.5 + bass * 0.8);
    
    // original soft glows, slightly stronger
    col += neon(0.80 + t * 0.03) * 0.10 * exp(-r * 1.3) * (0.5 + bass);
    col += neon(0.55 + t * 0.03) * 0.04 * (0.5 + 0.5 * sin(r * 22.0 - t * 1.5)) * exp(-r * 2.0);
    // ============================================================
    // END UPGRADED BACKGROUND
    // ============================================================

    float R = radiusAt(p, R0, spin);
    float inside = smoothstep(R, R - 0.006, r);

    if (inside > 0.0) {
        vec2 rd = p / max(r, 0.0001);
        vec2 tg = vec2(-rd.y, rd.x);

        float sp2 = fract((a + spin) * (NSPK / TAU));
        float u = (sp2 - 0.5) * 2.0;
        float body = 1.0 - smoothstep(R0 * 0.85, R0 * 1.0, r);

        float k = r / R0;
        vec3 nd = normalize(vec3(rd * (k * k * 1.1), 1.0));
        vec3 nc = normalize(vec3(rd * 0.45 + tg * (u * 1.5), 0.7));
        vec3 n = normalize(mix(nc, nd, body));
        vec3 rf = reflect(vec3(0.0, 0.0, -1.0), n);

        vec3 m = env(rf, t);

        vec3 L1 = normalize(vec3(-0.45, 0.70, 0.55));
        vec3 L2 = normalize(vec3(0.75, -0.30, 0.55));
        vec3 L3 = normalize(vec3(-0.20, -0.80, 0.45));
        m += vec3(1.0) * pow(max(dot(rf, L1), 0.0), 50.0) * 2.6;
        m += neon(0.52 + t * 0.03) * pow(max(dot(rf, L2), 0.0), 26.0) * 1.6;
        m += neon(0.90 + t * 0.03) * pow(max(dot(rf, L3), 0.0), 26.0) * 1.5;

        m += neon(0.74 + t * 0.03) * pow(1.0 - n.z, 3.0) * 0.6;

        col = mix(col, m, inside);
    } else {
        col += neon(0.70 + t * 0.03) * exp(-(r - R) * 10.0) * 0.10 * (0.4 + bass);
    }

    col *= 1.0 - 0.28 * dot(vUV - 0.5, vUV - 0.5) * 4.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.30), 1.0);
}