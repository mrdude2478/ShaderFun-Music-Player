// Neon Halo - radial spectrum ring, waveform loop, bass shockwaves
// Spectrum is mirrored around the ring (bass at top+bottom) and the whole halo slowly rotates
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel0; // waveform
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

#define TAU 6.28318530718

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

// saturated rainbow
vec3 pal(float x) {
    return 0.5 + 0.5 * cos(TAU * (x + vec3(0.0, 0.33, 0.67)));
}

void main() {
    vec2 uv = (vUV - 0.5) * 2.0;
    uv.x *= iResolution.x / iResolution.y;
    float t = iTime;

    float bass = getBass();
    float mid = getMid();
    float treble = getTreble();

    float r = length(uv);
    float a = atan(uv.y, uv.x);

    // angle coordinate 0..1, mirrored twice around the ring (bass at two opposite points), slowly rotating
    float rot = t * 0.10;
    float u = abs(fract((a + rot) / TAU * 2.0) * 2.0 - 1.0);

    // ---------- background ----------
    vec3 col = vec3(0.012, 0.0, 0.035);
    float rays = pow(0.5 + 0.5 * sin(a * 14.0 + t * 0.5 + r * 2.0), 8.0);
    col += vec3(0.25, 0.0, 0.6) * rays * exp(-r * 1.3) * (0.15 + mid * 0.8);

    // shockwaves rolling outward
    float ph = fract(r * 1.1 - t * 0.40);
    float ring1 = smoothstep(0.05, 0.0, abs(ph - 0.5));
    col += vec3(0.0, 0.55, 1.0) * ring1 * exp(-r * 1.4) * (0.06 + bass * 0.8);

    // ---------- bars ----------
    float N = 30.0;
    float cell = u * N;
    float id = floor(cell);
    float f = fract(cell);
    float bi = (id + 0.5) / N;
    float h = spec(0.01 + 0.68 * bi * bi);
    h = pow(h, 0.9);

    float R0 = 0.40 * (1.0 + bass * 0.12);
    float lenOut = 0.03 + h * 0.62;
    float lenIn = 0.02 + h * 0.16;

    float side = smoothstep(0.06, 0.2, f) * smoothstep(0.06, 0.2, 1.0 - f);
    float outer = step(R0, r) * smoothstep(R0 + lenOut, R0 + lenOut - 0.02, r);
    float inner = step(r, R0) * smoothstep(R0 - lenIn, R0 - lenIn + 0.02, r);
    float bar = (outer + inner * 0.8) * side;

    vec3 barCol = pow(pal(bi * 0.85 + t * 0.06), vec3(1.5)) * 1.5;
    float tip = smoothstep(lenOut - 0.06, lenOut, r - R0) * outer;
    col += barCol * bar * (0.55 + h * 0.5);
    col += barCol * tip * side * 0.6 + vec3(1.0) * tip * tip * side * 0.35;

    // bar glow
    float gOut = exp(-max(r - R0 - lenOut, 0.0) * 14.0) * step(R0, r);
    col += barCol * gOut * side * h * 0.35;

    // base ring
    float ring = smoothstep(0.012, 0.0, abs(r - R0));
    col += mix(vec3(1.0, 0.1, 0.7), vec3(0.0, 1.0, 1.0), 0.5 + 0.5 * sin(a * 3.0 + t)) * ring * (0.7 + bass * 1.2);
    col += vec3(1.0, 0.2, 0.7) * exp(-abs(r - R0) * 20.0) * (0.08 + bass * 0.35);

    // ---------- waveform loop ----------
    float w = texture2D(iChannel0, vec2(u * 0.98, 0.0)).r * 2.0 - 1.0;
    float R1 = R0 * 0.62 + w * 0.10;
    float wl = smoothstep(0.014, 0.0, abs(r - R1));
    col += vec3(0.6, 1.0, 0.2) * wl * 1.1;
    col += vec3(0.6, 1.0, 0.2) * exp(-abs(r - R1) * 25.0) * 0.18;

    // ---------- core ----------
    col += vec3(1.0, 0.35, 0.8) * exp(-r * 9.0) * (0.25 + bass * 1.6);
    col += vec3(1.0, 0.95, 1.0) * exp(-r * 28.0) * (0.4 + treble * 1.5);

    col *= 1.0 - 0.18 * r * r;
    col = col / (1.0 + col * 0.35);
    gl_FragColor = vec4(col, 1.0);
}
