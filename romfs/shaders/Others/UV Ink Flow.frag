// UV Ink Flow - black-light fluid with glowing fluorescent threads
// Bass swells the flow, mids tighten the threads, treble makes them sparkle
precision highp float;
//!scroller off
//!audio off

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

// pure, fully saturated hue wheel -> fluorescent colours
vec3 pal(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

void main() {
    vec2 uv = (vUV - 0.5) * 2.0;
    uv.x *= iResolution.x / iResolution.y;
    float t = iTime;

    float bass = getBass();
    float mid = getMid();
    float treble = getTreble();

    vec2 p = uv * (1.5 + 0.15 * sin(t * 0.17));

    // layered sine domain warp -> liquid flow
    float amp = 0.62 + bass * 0.30;
    for (int i = 1; i < 6; i++) {
        float fi = float(i);
        p.x += amp / fi * sin(fi * 1.35 * p.y + t * 0.45 + fi * 1.7);
        p.y += amp / fi * cos(fi * 1.15 * p.x - t * 0.38 + fi * 0.9);
    }

    // scalar field to draw contours of
    float ph = 0.9 * length(p) + 0.55 * sin(p.x * 1.1 + t * 0.2) + 0.45 * sin(p.y * 1.3 - t * 0.17);
    float ph2 = 0.5 * (p.x + p.y) + 0.35 * sin(length(p) * 2.1 - t * 0.3);

    // dark ink base with a faint tint
    vec3 col = vec3(0.012, 0.0, 0.035);
    col += pal(ph * 0.12 + t * 0.03) * 0.03;

    // soft fluorescent fill between threads
    float fillW = 0.5 + 0.5 * sin(ph * 6.2831 * 1.0);
    col += pal(ph * 0.18 + 0.5 + t * 0.04) * pow(fillW, 4.0) * (0.07 + bass * 0.25);

    // primary glowing threads
    float f1 = fract(ph * 2.0);
    float tri1 = 1.0 - abs(f1 * 2.0 - 1.0);              // 0..1..0, peak mid-cell
    float sharp = 16.0 + mid * 40.0;
    float thread1 = pow(tri1, sharp);
    float halo1 = pow(tri1, 3.0) * 0.18;
    vec3 c1 = pal(ph * 0.22 + t * 0.05);
    c1 *= 1.4;
    col += c1 * (thread1 * (0.9 + bass * 1.2 + treble * 0.8) + halo1 * (0.4 + bass));
    col += vec3(1.0) * pow(tri1, sharp * 2.5) * 0.45 * (0.3 + treble * 1.2);

    // secondary complementary threads
    float f2 = fract(ph2 * 1.3);
    float tri2 = 1.0 - abs(f2 * 2.0 - 1.0);
    float thread2 = pow(tri2, 24.0 + mid * 30.0);
    vec3 c2 = pal(ph2 * 0.2 + 0.5 - t * 0.04);
    c2 *= 1.4;
    col += c2 * thread2 * (0.5 + treble * 1.4);

    // sparkle on treble
    float sp = pow(max(0.0, sin(p.x * 14.0) * sin(p.y * 14.0 + t * 2.0)), 18.0);
    col += vec3(1.0, 0.95, 1.0) * sp * treble * 1.2;

    col *= 1.0 - 0.25 * dot(uv * 0.55, uv * 0.55);
    col = col / (1.0 + col * 0.35);
    gl_FragColor = vec4(col, 1.0);
}
