// Heartbeat Fractal - inspired by "Fractal Anxiety"
// Same abs-fold + orbit-trap idea, but drawn as neon tubes on black.
// The nervous shudder follows the bass (calm when quiet, trembling on every kick),
// and the spectrum runs outward along the radius: bass in the heart, treble at the rim.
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

vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

void main() {
    vec2 p = vUV - 0.5;
    p.x *= iResolution.x / iResolution.y;
    float t = iTime;
    float bass = getBass();
    float mid = getMid();

    float a = 0.785 + 0.45 * sin(t * 0.11);   // sways within a range that avoids the fold's degenerate (90-degree) angles
    float b = t * 60.0;
    mat2 rot = mat2(cos(a), sin(a), -sin(a), cos(a));

    // the "anxiety": a tremor whose strength follows the bass
    p += vec2(sin(b), cos(b * 1.3)) * (0.0012 + bass * bass * 0.010);

    float l = length(p);
    float ringR = 0.15 + mid * 0.05;
    float wob = (0.4 + bass * 2.5) * 0.012;

    float best = 1000.0;
    float bestI = 0.0;
    for (int i = 0; i < 16; i++) {
        p *= rot;
        p = abs(p) * 1.2 - 1.0;
        float d = abs(dot(p, p) - sin(b + l * 20.0) * wob - ringR);
        if (d < best) {
            best = d;
            bestI = float(i);
        }
    }

    // neon tube + soft body around the trap
    float tube = exp(-best * 70.0);
    float body = smoothstep(0.10, 0.0, best);

    // spectrum along the radius lights the rings up
    float lvl = spec(clamp(l * 1.3, 0.0, 0.95));
    float lit = 0.45 + 1.8 * clamp(lvl * (1.2 + l * 3.0), 0.0, 1.0);

    float hue = 0.02 + bestI * 0.045 + l * 1.4 - t * 0.05;
    vec3 col = neon(hue) * (tube * 1.5 + body * 0.35) * lit;

    // white-hot rim on the tubes
    col += vec3(1.0, 0.95, 0.9) * pow(tube, 3.0) * 0.5 * lit;

    // radial fade, glowing core
    col *= 1.0 - pow(l * 1.15, 4.0);
    col += vec3(1.0, 0.7, 0.9) * pow(max(0.0, 0.22 - l) / 0.22, 3.0) * (0.7 + bass * 2.0);

    gl_FragColor = vec4(col / (1.0 + col * 0.3), 1.0) * min(1.0, t * 0.5);
}
