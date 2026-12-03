// Julia Threads - glowing silk threads spun from a Julia set
// Two orbit traps (a cross and a ring) are lit like thread, in Rocaille-style colours.
// Bass breathes the zoom, the low and mid bands light the two kinds of thread,
// the treble drifts the colours.
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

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

vec3 tanh3(vec3 x) {
    vec3 e = exp(-2.0 * abs(x));
    return sign(x) * (1.0 - e) / (1.0 + e);
}

void main() {
    vec2 z = (vUV - 0.5) * 2.0;
    z.x *= iResolution.x / iResolution.y;
    float t = iTime;
    float bass = getBass();
    float mid = getMid();
    float treble = getTreble();

    z *= 1.0 - bass * 0.10;
    float ra = t * 0.05;
    z = mat2(cos(ra), -sin(ra), sin(ra), cos(ra)) * z;

    // c walks along the edge of the Mandelbrot set's main cardioid, where the Julia sets are
    // always connected and full of swirling filigree (a hair inside, so they stay solid)
    float a = t * 0.07 + 0.5 * sin(t * 0.045);
    vec2 c = (0.5 * vec2(cos(a), sin(a)) - 0.25 * vec2(cos(2.0 * a), sin(2.0 * a))) * (0.985 + 0.01 * bass);

    float trapX = 1000.0;
    float trapR = 1000.0;
    float n = 0.0;
    for (int i = 0; i < 22; i++) {
        z = vec2(z.x * z.x - z.y * z.y, 2.0 * z.x * z.y) + c;
        trapX = min(trapX, min(abs(z.x), abs(z.y)));
        trapR = min(trapR, abs(length(z) - 0.75));
        n += 1.0;
        if (dot(z, z) > 64.0) break;
    }

    float h = n * 0.30 + trapR * 5.0 + trapX * 3.0 + t * 0.08 + treble * 1.5;
    vec3 colA = cos(h + vec3(0.0, 1.0, 2.0)) + 1.0;
    vec3 colB = cos(h + 3.0 + trapX * 4.0 + vec3(0.0, 1.0, 2.0)) + 1.0;

    float gA = 0.012 / (trapX + 0.012);
    float gR = 0.010 / (trapR + 0.010);

    vec3 col = colA * gA * (0.22 + spec(0.03) * 0.9 + bass * 0.5)
             + colB * gR * (0.22 + mid * 1.2);

    col = tanh3(col * 0.9);
    col *= 1.0 - 0.25 * dot(vUV - 0.5, vUV - 0.5) * 4.0;
    gl_FragColor = vec4(col, 1.0);
}
