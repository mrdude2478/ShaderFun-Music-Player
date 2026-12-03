// Neon Truchet Flow - scrolling quarter-circle tiles with light pulses racing along the paths
// Light: two layers, one hash + one atan each
precision highp float;
//!scroller off
//!audio off

uniform vec3 iResolution;
uniform float iTime;
varying vec2 vUV;

#define TAU 6.28318530718

float hash21(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }

vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

vec3 layer(vec2 p, float t, float seed, float width, float hueOff) {
    vec2 id = floor(p);
    vec2 f = fract(p);
    float rnd = hash21(id + seed);
    if (rnd > 0.5) f.x = 1.0 - f.x;

    // two quarter arcs, centres at opposite corners
    float d1 = length(f) - 0.5;
    float d2 = length(f - 1.0) - 0.5;
    float use1 = step(abs(d1), abs(d2));
    float d = abs(mix(d2, d1, use1));
    vec2 q = mix(f - 1.0, f, use1);

    // light waves sweep diagonally across the whole pattern (continuous across tiles)
    float pulse = pow(0.5 + 0.5 * sin((p.x + p.y * 0.7) * 1.3 - t * 2.2 + seed), 5.0);

    float core = smoothstep(width, 0.0, d);
    float halo = exp(-d * 16.0);
    // smooth rainbow gradient across the screen, slowly cycling
    vec3 c = neon(hueOff + p.x * 0.045 + p.y * 0.03 + t * 0.03);
    return c * (core * (0.60 + pulse * 1.3) + halo * (0.18 + pulse * 0.25)) + vec3(1.0) * core * pulse * 0.22;
}

void main() {
    vec2 uv = (vUV - 0.5) * 2.0;
    uv.x *= iResolution.x / iResolution.y;
    float t = iTime;

    vec3 col = vec3(0.01, 0.0, 0.035);

    vec2 drift = vec2(t * 0.20, t * 0.11);
    col += layer(uv * 3.2 + drift, t, 0.0, 0.055, 0.00);
    col += layer(uv * 6.0 - drift * 1.6 + 7.3, t * 1.2, 5.0, 0.040, 0.50) * 0.55;

    col *= 1.0 - 0.28 * dot(uv * 0.5, uv * 0.5);
    gl_FragColor = vec4(col / (1.0 + col * 0.3), 1.0);
}
