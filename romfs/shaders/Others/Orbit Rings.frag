// Orbit Rings - comet-trailed dots circling concentric neon rings
// Light: 8 rings, one atan, a few sin/cos per ring
precision highp float;
//!scroller off
//!audio off

uniform vec3 iResolution;
uniform float iTime;
varying vec2 vUV;

#define TAU 6.28318530718

vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

void main() {
    vec2 uv = (vUV - 0.5) * 2.0;
    uv.x *= iResolution.x / iResolution.y;
    float t = iTime;

    float r = length(uv);
    float a = atan(uv.y, uv.x);

    vec3 col = vec3(0.01, 0.0, 0.035);

    // faint rotating spokes
    col += vec3(0.15, 0.0, 0.3) * pow(0.5 + 0.5 * sin(a * 12.0 + t * 0.3), 10.0) * exp(-r * 1.2) * 0.25;

    for (int i = 0; i < 8; i++) {
        float fi = float(i);
        float R = 0.13 + fi * 0.145;
        float dir = mod(fi, 2.0) * 2.0 - 1.0;
        float speed = (1.6 - fi * 0.14) * dir;
        float ph = t * speed + fi * 1.9;

        vec3 c = neon(fi * 0.12 + t * 0.04);

        // thin base ring
        float dr = abs(r - R);
        float ring = smoothstep(0.006, 0.0, dr);
        col += c * ring * 0.30;

        // two comets per ring, opposite each other; trail = angular distance behind the nearest head
        float da  = min(mod((a - ph) * dir, TAU), mod((a - ph - 3.14159265) * dir, TAU));
        float onRing = smoothstep(0.026, 0.0, dr);
        col += c * exp(-da * 2.0) * onRing * 1.7;
        col += c * exp(-dr * 20.0) * exp(-da * 3.0) * 0.22;

        // glowing heads (distance to the nearer of the two)
        vec2 hp = R * vec2(cos(ph), sin(ph));
        float dm = min(length(uv - hp), length(uv + hp));
        col += c * (exp(-dm * 45.0) * 1.1 + exp(-dm * 12.0) * 0.12);
        col += vec3(1.0) * exp(-dm * 140.0) * 0.9;
    }

    // pulsing core
    float pulse = 0.65 + 0.35 * sin(t * 2.0);
    col += vec3(1.0, 0.25, 0.7) * exp(-r * 10.0) * pulse * 1.2;
    col += vec3(1.0, 0.95, 0.9) * exp(-r * 40.0);

    col *= 1.0 - 0.25 * r * r * 0.5;
    gl_FragColor = vec4(col / (1.0 + col * 0.3), 1.0);
}
