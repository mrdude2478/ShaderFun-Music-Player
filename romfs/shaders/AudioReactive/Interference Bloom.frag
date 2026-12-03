// Interference Bloom - four wave sources drifting through each other
// Where their ripples meet they make glowing contour lines; constructive crossings flash white-hot.
// Each source swells with its own part of the spectrum, bass lifts the overall glow.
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

vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

void main() {
    vec2 p = (vUV - 0.5) * 2.0;
    float asp = iResolution.x / iResolution.y;
    p.x *= asp;
    float t = iTime;
    float bass = getBass();

    float field = 0.0;
    float wsum = 0.0;
    vec3 dots = vec3(0.0);

    for (int k = 0; k < 4; k++) {
        float fk = float(k);
        float band = clamp(spec(0.015 + 0.20 * fk * fk * 0.35 + 0.02 * fk) * (1.2 + 0.9 * fk), 0.0, 1.0);

        vec2 pos = vec2(cos(t * (0.21 + 0.06 * fk) + fk * 1.9) * 0.62 * asp,
                        sin(t * (0.17 + 0.05 * fk) + fk * 2.7) * 0.60);
        float d = length(p - pos);
        float w = 0.55 + band * 1.1;

        field += w * cos(d * (14.0 + 2.2 * fk) - t * (1.4 + 0.25 * fk) + fk * 1.3);
        wsum += w;

        // a bright seed where each source sits
        dots += neon(0.12 + fk * 0.22 + t * 0.03) * exp(-d * 16.0) * (0.4 + band * 1.6);
    }

    float v = field / wsum;                                   // -1 .. 1
    float lines = pow(0.5 + 0.5 * cos(field * 2.4), 6.0);     // thin contour lines
    float soft = 0.5 + 0.5 * v;

    float hue = v * 0.60 + length(p) * 0.18 + t * 0.04;
    vec3 col = neon(hue) * (lines * 1.5 + soft * soft * 0.30) * (0.65 + bass * 0.9);
    col += vec3(1.0, 0.95, 0.9) * smoothstep(0.72, 1.0, v) * (0.5 + bass * 0.8);   // constructive flash
    col += dots;

    col *= 1.0 - 0.28 * dot(vUV - 0.5, vUV - 0.5) * 4.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.35), 1.0);
}
