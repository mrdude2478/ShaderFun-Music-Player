// Tesla Storm - plasma globe with lightning arcs
// Each arc is driven by its own slice of the spectrum, bass flashes the whole globe
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel0; // waveform
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

#define PI 3.14159265359
#define TAU 6.28318530718

float spec(float x) {
    return texture2D(iChannel1, vec2(clamp(x, 0.0, 0.99), 0.0)).r;
}

float getBass() {
    float s = 0.0;
    for (int i = 0; i < 5; i++) s += spec(float(i) / 50.0);
    return s * 0.2;
}

float getTreble() {
    float s = 0.0;
    for (int i = 0; i < 6; i++) s += spec(0.5 + float(i) * 0.08);
    return s / 6.0;
}

float hash11(float n) { return fract(sin(n * 91.3458) * 47453.5453); }

// 1D value noise
float noise1(float x) {
    float i = floor(x);
    float f = fract(x);
    f = f * f * (3.0 - 2.0 * f);
    return mix(hash11(i), hash11(i + 1.0), f);
}

vec3 arcColor(float i) {
    // fluorescent set: magenta, cyan, lime, orange, violet, hot pink, aqua
    vec3 c = vec3(1.0, 0.1, 0.9);
    if (i > 0.5) c = vec3(0.0, 0.95, 1.0);
    if (i > 1.5) c = vec3(0.55, 1.0, 0.05);
    if (i > 2.5) c = vec3(1.0, 0.5, 0.0);
    if (i > 3.5) c = vec3(0.5, 0.2, 1.0);
    if (i > 4.5) c = vec3(1.0, 0.1, 0.4);
    if (i > 5.5) c = vec3(0.1, 1.0, 0.7);
    return c;
}

void main() {
    vec2 uv = (vUV - 0.5) * 2.0;
    uv.x *= iResolution.x / iResolution.y;
    float t = iTime;

    float bass = getBass();
    float treble = getTreble();

    float r = length(uv);
    float a = atan(uv.y, uv.x);
    float R = 0.86; // globe radius

    // ---------- inside the globe ----------
    vec3 col = vec3(0.015, 0.0, 0.05);
    col += vec3(0.10, 0.0, 0.22) * exp(-r * 1.6);
    // swirling mist
    float mist = 0.5 + 0.5 * sin(a * 3.0 + t * 0.7 + sin(r * 7.0 - t) * 2.0);
    col += vec3(0.25, 0.0, 0.45) * mist * exp(-r * 2.2) * 0.35;

    float arcs = 0.0;
    vec3 arcCol = vec3(0.0);

    for (int i = 0; i < 7; i++) {
        float fi = float(i);
        float seed = fi * 7.31;

        // each arc listens to its own frequency band
        float s = spec(0.02 + 0.55 * (fi / 7.0) * (fi / 7.0) + 0.01);
        s = pow(s, 0.9);

        // wandering base angle
        float ang = fi * (TAU / 7.0) + t * (0.12 + hash11(seed) * 0.18) * (mod(fi, 2.0) * 2.0 - 1.0)
                  + 1.1 * sin(t * (0.28 + 0.07 * fi) + fi * 2.3);

        float dAng = mod(a - ang + PI, TAU) - PI;

        // two strands (main + fork), jagged by layered noise along the radius
        float j1 = (noise1(r * 6.0 + t * 5.0 + seed) - 0.5) * 1.1
                 + (noise1(r * 17.0 - t * 9.0 + seed * 1.7) - 0.5) * 0.35;
        float j2 = (noise1(r * 8.0 + t * 6.0 + seed + 31.0) - 0.5) * 1.3
                 + (noise1(r * 21.0 - t * 8.0 + seed * 2.3) - 0.5) * 0.4;

        float amp = 0.25 + r * 0.55;
        float d1 = r * abs(dAng - j1 * amp);
        float d2 = r * abs(dAng - j2 * amp * 1.2 - 0.05);

        float g1 = 0.0080 / (d1 + 0.0040);
        float g2 = 0.0050 / (d2 + 0.0035);

        float inten = (0.30 + s * 2.4 + bass * 0.8);
        float hot = 1.0 + 2.5 * smoothstep(R * 0.80, R, r); // arcs glow hotter where they hit the glass
        float strand = (g1 + g2 * 0.6) * inten * hot;

        // fade out near the core so they emerge from it
        strand *= smoothstep(0.03, 0.14, r);

        vec3 c = arcColor(fi);
        arcCol += c * strand;
        arcs += strand;
    }

    col += arcCol;
    col += vec3(1.0) * pow(clamp(arcs * 0.35, 0.0, 3.0), 2.0) * 0.18; // white-hot cores

    // bass flash inside the globe
    col += vec3(0.55, 0.1, 1.0) * bass * bass * 0.35 * exp(-r * 1.3);

    // plasma core
    float cr = 0.07 + bass * 0.05;
    float flick = 0.7 + 0.3 * sin(t * 40.0 + a * 5.0);
    col += vec3(1.0, 0.45, 1.0) * exp(-r * 10.0) * (0.6 + bass * 1.8) * flick;
    col += vec3(1.0, 1.0, 1.0) * exp(-r * 38.0) * 1.2;

    // clip to globe, add glass rim + outer glow
    float inside = 1.0 - smoothstep(R - 0.006, R, r);
    col *= inside;

    float rim = smoothstep(R - 0.10, R, r) * (1.0 - smoothstep(R, R + 0.012, r));
    col += vec3(0.1, 0.8, 1.0) * rim * (0.25 + treble * 1.2);
    float rimLine = smoothstep(0.010, 0.0, abs(r - R));
    col += vec3(0.6, 0.9, 1.0) * rimLine * 0.35;

    float outside = 1.0 - inside;
    col += outside * vec3(0.25, 0.0, 0.5) * exp(-(r - R) * 4.5) * (0.35 + bass * 0.9);
    col += outside * vec3(0.0, 0.3, 0.6) * exp(-(r - R) * 9.0) * treble * 0.7;

    // glass highlight
    float hl = smoothstep(0.35, 0.0, length(uv - vec2(-0.38, 0.45)));
    col += vec3(0.5, 0.7, 1.0) * hl * 0.05 * inside;

    col = col / (1.0 + col * 0.45);
    gl_FragColor = vec4(col, 1.0);
}
