// Smoke / energy 2D shader
// Converted for ShaderFun (Nintendo Switch, GLSL ES 2.0)
//!scroller off

precision highp float;

uniform vec3  iResolution;
uniform float iTime;
uniform sampler2D iChannel0;   // waveform

#define PI 3.14159265359

// Returns a single audio waveform sample at position r.x ∈ [0,1]
float music(vec2 r) {
    return texture2D(iChannel0, vec2(r.x, 0.5)).x;
}

mat2 rot(float a) {
    float c = cos(a), s = sin(a);
    return mat2(c, -s, s, c);
}

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float vnoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float fbm(vec2 p) {
    float v = 0.0, amp = 0.5;
    mat2 m = rot(0.55);
    for (int i = 0; i < 5; i++) {
        v += amp * vnoise(p);
        p = m * p * 2.03 + 13.7;
        amp *= 0.5;
    }
    return v;
}

void main() {
    vec2 fragCoord = gl_FragCoord.xy;
    vec2 uv = (fragCoord - 0.5 * iResolution.xy) / iResolution.y;
    float t = iTime;

    // Subtle camera shake
    uv.x += 0.006 * sin(t * 5.7) * sin(t * 1.31);
    uv.y += 0.005 * sin(t * 4.3 + 2.0) * sin(t * 0.87);
    
    float m = (music(abs(uv) / 22.001)) * 0.5 + 0.5;

    float r      = length(uv);
    float ang    = atan(uv.y, uv.x);
    float breathe = 1.0 + 0.06 * sin(t * 1.25) + 0.03 * sin(t * 3.1 + 1.7);
    float twist  = (1.8 / (r + 0.55)) * sin(t * 0.22)
                 + 0.06 * t
                 + 0.30 * sin(ang * 3.0 + t * 0.30);

    vec2 p = rot(twist) * uv * (2.8 / breathe);
    p += 0.22 * vec2(sin(p.y * 2.6 + t * 1.6), cos(p.x * 2.6 - t * 1.1));

    // Domain warping (two-level fbm)
    vec2 q = vec2(fbm(p + t * 0.11),
                  fbm(p + vec2(5.2, 1.3) - t * 0.09));
    vec2 w = vec2(fbm(p + 3.2 * q + vec2(1.7, 9.2) + 0.16 * m),
                  fbm(p + 3.2 * q + vec2(8.3, 2.8) - 0.14 * m));
    float f = fbm(p + 4.0 * w);

    float folds = 0.5 + 0.5 * sin(f * 24.0 - t * 2.4 + r * 7.0);
    float rings = 0.5 + 0.5 * sin(r * 13.0 - t * 3.2 + f * 9.0);

    // Dark red/orange palette
    vec3 col = mix(vec3(0.01, 0.0, 0.02),        // dark violet
               vec3(0.05, 0.1, 0.3),          // deep blue
               smoothstep(0.25, 0.70, (f*m)*1.2));
col = mix(col, vec3(0.15, 0.3, 0.6), smoothstep(0.60, 0.95, f));
col += vec3(0.3, 0.5, 1.0) * pow(folds, 3.0) * smoothstep(0.5, 1.0, f) * 0.3;
col += vec3(0.2, 0.4, 0.9) * pow(rings, 10.0) * 0.25;
col += vec3(0.05, 0.1, 0.35) * exp(-r * 3.5) * (0.5 + 0.5 * sin(t * 2.1));

    // Breathing brightness + radial vignette
    col *= 0.72 + 0.15 * sin(t * 1.25 + 0.5) * m;
    col *= mix(0.2, 1.0, smoothstep(1.5, 0.15, r));

    // Dithering (kills banding in the dark regions)
    col += (hash21(fragCoord + floor(t * 24.0) * 17.3) - 0.5) * 0.025;

    gl_FragColor = vec4(col, 1.0);
}