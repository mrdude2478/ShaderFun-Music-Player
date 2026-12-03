// Polygon Pulse - nested neon polygons, one layer per frequency band
// Triangles, squares, pentagons and hexagons spin in alternating directions.
// Each layer swells and brightens with its own slice of the spectrum, bass pulses the heart.
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

// ---- audio tuning ----
#define GAIN 2.0
#define CURVE 0.75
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

vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

// signed distance to a regular polygon with n sides and circumradius R (negative inside)
float sdPoly(vec2 p, float n, float R) {
    float an = PI / n;
    vec2 acs = vec2(cos(an), sin(an));
    float bn = mod(atan(p.x, p.y), 2.0 * an) - an;
    p = length(p) * vec2(cos(bn), abs(sin(bn)));
    p -= R * acs;
    p.y += clamp(-p.y, 0.0, R * acs.y);
    return length(p) * sign(p.x);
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

    // dark backdrop with slowly turning rays and a pulse ring
    vec3 col = mix(vec3(0.03, 0.0, 0.08), vec3(0.0, 0.0, 0.03), clamp(r * 0.6, 0.0, 1.0));
    col += vec3(0.25, 0.0, 0.5) * pow(0.5 + 0.5 * sin(a * 12.0 + t * 0.3), 10.0) * exp(-r * 1.1) * 0.25;
    col += neon(0.55 + t * 0.03) * smoothstep(0.03, 0.0, abs(r - (0.25 + 0.7 * fract(t * 0.25)))) * (0.10 + bass * 0.4) * (1.0 - fract(t * 0.25));

    for (int ii = 0; ii < 8; ii++) {
        float i = float(ii);
        float u = i / 7.0;
        float band = clamp(lvl(0.012 + 0.55 * u * u) * (1.1 + 1.6 * u), 0.0, 1.0);

        float sides = 3.0 + mod(i, 4.0);                                // 3,4,5,6,3,4,5,6
        float dir = mod(i, 2.0) * 2.0 - 1.0;
        float rot = t * (0.14 + 0.035 * i) * dir + i * 0.5;
        float R = (0.10 + 0.118 * i) * (1.0 + 0.32 * band);

        vec2 q = mat2(cos(rot), -sin(rot), sin(rot), cos(rot)) * p;
        float d = sdPoly(q, sides, R);

        vec3 c = neon(i * 0.115 + t * 0.04);
        float edge = 0.013 / (abs(d) + 0.013);
        float inner = exp(max(-d, 0.0) * -9.0) * step(d, 0.0);

        col += c * (edge * (0.30 + band * 1.5) + inner * (0.07 + band * 0.50)) * 0.62;
    }

    // glowing heart
    col += vec3(1.0, 0.25, 0.75) * exp(-r * 9.0) * (0.5 + bass * 2.2);
    col += vec3(1.0, 0.95, 0.9) * exp(-r * 34.0) * (0.6 + treble);

    col *= 1.0 - 0.20 * dot(vUV - 0.5, vUV - 0.5) * 4.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.30), 1.0);
}
