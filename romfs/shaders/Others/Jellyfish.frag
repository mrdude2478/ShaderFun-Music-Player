// JellyFish - bioluminescent jellyfish rising through the midnight zone
// Bass makes the bells pulse and the wake glow; treble ignites drifting plankton.
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

// ---- audio tuning ----
#define GAIN 3.0     // sensitivity: raise if it's too calm, lower if it's always maxed
#define CURVE 0.45   // below 1.0 lifts quiet sounds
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
vec2 hash22(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.xx + p3.yz) * p3.zy);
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

    // midnight water
    vec3 col = mix(vec3(0.002, 0.010, 0.018), vec3(0.000, 0.002, 0.008), vUV.y);

    // god rays from the unseen surface
    float rays = 0.0;
    for (int i = 0; i < 3; i++) {
        float fi = float(i);
        float c = sin(t * (0.05 + fi * 0.02) + fi * 2.1) * 0.5;
        rays += pow(max(0.0, sin((p.x - c) * (2.2 + fi * 0.8) + p.y * 0.4)), 6.0);
    }
    col += vec3(0.10, 0.30, 0.38) * rays * smoothstep(-0.2, 1.0, p.y) * (0.05 + treble * 0.10);

    // distant plankton
    vec2 pq = p * 14.0;
    vec2 pid = floor(pq);
    float ph2 = hash21(pid);
    vec2 cf = fract(pq) - 0.5;
    float dotm = smoothstep(0.22, 0.03, length(cf));
    float ptw = pow(max(0.0, sin(t * (0.5 + ph2 * 2.0) + ph2 * 45.0)), 16.0);
    col += vec3(0.35, 0.70, 0.80) * step(0.90, ph2) * dotm * ptw * (0.35 + treble * 1.2);

    // ---- jellyfish ----
    for (int j = 0; j < 3; j++) {
        float fj = float(j);
        float h1 = hash11(fj * 17.31 + 0.9);
        float h2 = hash11(fj * 41.77 + 3.3);
        float rise = mod(t * (0.055 + h1 * 0.035) + h2 * 3.0, 2.6) - 1.35;
        vec2 c = vec2(sin(t * 0.11 + fj * 2.4) * (0.35 + 0.35 * h1) * asp * 0.8, rise);

        float pulse = 0.5 + 0.5 * sin(t * (1.6 + h2) + fj * 2.0);
        pulse = 0.75 + pulse * (0.25 + bass * 0.55);

        vec3 jcol = neon(0.52 + fj * 0.14 + t * 0.01);  // cyan -> violet -> magenta
        float sc = 0.75 + h1 * 0.5;
        vec2 q = (p - c) / sc;

        // tentacles trail behind the bell
        float tent = 0.0;
        for (int k = 0; k < 5; k++) {
            float fk = float(k) - 2.0;
            float tx = fk * 0.045 + sin(q.y * 6.0 - t * (1.5 + h2) + fk * 1.3)
                     * 0.030 * smoothstep(0.0, -0.5, q.y);
            float d = abs(q.x - tx);
            float len = smoothstep(0.02, -0.05, q.y) * smoothstep(-0.85, -0.30, q.y);
            tent += exp(-d * 90.0) * len;
        }
        col += jcol * tent * 0.35 * pulse;

        // bell: the top half of an ellipse
        float bell = length(q / vec2(0.20, 0.16)) - 1.0;
        bell = max(bell, -q.y - 0.01);
        float bellM = smoothstep(0.015, -0.015, bell);

        // inner organs glow hotter
        float core = length((q - vec2(0.0, 0.03)) / vec2(0.11, 0.075));
        float coreGlow = exp(-core * 2.6);
        vec3 bellCol = jcol * (0.30 + 0.50 * pulse) + vec3(1.0) * coreGlow * 0.35 * pulse;

        // glowing skirt along the bell edge
        float skirt = exp(-abs(bell) * 30.0) * step(-0.02, q.y);
        col += jcol * skirt * 0.9 * pulse;

        col = mix(col, bellCol + col * 0.55, bellM * 0.85);

        // ambient halo
        col += jcol * exp(-length(q) * 2.2) * 0.10 * pulse;
    }

    col *= 1.0 - 0.32 * dot(vUV - 0.5, vUV - 0.5) * 4.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.30), 1.0);
}
