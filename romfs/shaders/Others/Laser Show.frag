// Laser Show - club lasers crossing through haze
// Light: 3 emitters, 2 beam sets each, one atan per emitter
precision highp float;
//!scroller off
//!audio off

uniform vec3 iResolution;
uniform float iTime;
varying vec2 vUV;

// fan of thin beams from emitter e, colour c
vec3 fan(vec2 p, vec2 e, vec3 c, float t, float speed, float count, float thin) {
    vec2 d = p - e;
    float dist = length(d);
    float a = atan(d.y, d.x);
    float aa = a + t * speed;

    // beams
    float b = abs(sin(aa * count));
    float beam = pow(b, thin) + pow(b, thin * 0.12) * 0.10; // sharp core + soft bloom
    // counter-rotating second set, wider and softer
    float b2 = abs(sin(a * (count * 0.5) - t * speed * 0.7 + 1.0));
    float beam2 = pow(b2, thin * 0.5) * 0.5;

    // only shine upward / outward, fade with distance
    float cone = smoothstep(-0.05, 0.35, sin(a));
    float fall = 1.0 / (1.0 + dist * 0.9);
    // bright hot spot at the emitter
    float hot = 0.02 / (dist + 0.02);
    return c * (beam + beam2) * cone * fall * 1.8 + c * hot * 1.0;
}

void main() {
    vec2 uv = (vUV - 0.5) * 2.0;
    float asp = iResolution.x / iResolution.y;
    uv.x *= asp;
    float t = iTime;

    // dark club with soft drifting haze
    vec3 col = vec3(0.01, 0.0, 0.04);
    float haze = 0.5 + 0.5 * sin(uv.x * 2.1 + t * 0.30 + sin(uv.y * 3.0 - t * 0.2) * 1.5);
    col += vec3(0.10, 0.0, 0.18) * haze * (0.5 + 0.5 * (vUV.y)) * 0.6;

    vec2 e1 = vec2(-0.9 * asp, -1.05);
    vec2 e2 = vec2(0.0, -1.05);
    vec2 e3 = vec2(0.9 * asp, -1.05);

    col += fan(uv, e1, vec3(0.1, 1.0, 0.2), t, 0.45, 9.0, 60.0);
    col += fan(uv, e2, vec3(1.0, 0.05, 0.7), t, -0.35, 11.0, 70.0);
    col += fan(uv, e3, vec3(0.0, 0.8, 1.0), t, 0.40, 9.0, 60.0);

    // a sweeping top-down scanner in violet/orange
    float sweep = pow(abs(sin(uv.x * 4.0 + sin(t * 0.7) * 3.0 + uv.y * 1.5)), 90.0);
    col += vec3(1.0, 0.45, 0.0) * sweep * smoothstep(-0.2, 0.9, uv.y) * 0.5;

    col *= 1.0 - 0.22 * dot(uv * 0.5, uv * 0.5);
    gl_FragColor = vec4(col / (1.0 + col * 0.35), 1.0);
}
