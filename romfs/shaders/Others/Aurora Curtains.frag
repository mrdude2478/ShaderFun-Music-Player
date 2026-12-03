// Aurora Curtains - shimmering fluorescent aurora ribbons over a mirror lake
// Light: 3 layers of sines, one hash for stars
precision highp float;
//!scroller off
//!audio off

uniform vec3 iResolution;
uniform float iTime;
varying vec2 vUV;

float hash21(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }

// aurora for a point (x, y) above the horizon; returns colour
vec3 aurora(float x, float y, float t) {
    vec3 sum = vec3(0.0);
    for (int i = 0; i < 3; i++) {
        float fi = float(i);
        float base = 0.05 + fi * 0.085;
        float curve = base + 0.10 * sin(x * (1.6 + fi * 0.5) + t * (0.35 + fi * 0.12) + fi * 2.0)
                           + 0.05 * sin(x * (3.7 + fi) - t * 0.5 + fi);
        float dy = y - curve;
        // sharp bottom edge, long soft fade upward
        float shape = smoothstep(-0.03, 0.0, dy) * exp(-max(dy, 0.0) * (2.6 + fi * 0.7));
        // vertical rays
        float rays = 0.55 + 0.45 * sin(x * (30.0 + fi * 9.0) + sin(x * 3.0 + t) * 2.5 + t * (0.8 + fi * 0.3));
        float shimmer = 0.8 + 0.2 * sin(t * 1.7 + x * 5.0 + fi * 3.0);
        // colour climbs from green through cyan to magenta
        vec3 c = mix(vec3(0.15, 1.0, 0.25), vec3(0.0, 0.9, 1.0), smoothstep(0.0, 0.18, dy));
        c = mix(c, vec3(1.0, 0.1, 0.8), smoothstep(0.15, 0.50, dy));
        sum += c * shape * rays * shimmer * (0.9 - fi * 0.15);
    }
    return sum;
}

void main() {
    vec2 uv = vUV;
    float asp = iResolution.x / iResolution.y;
    float t = iTime;
    float horizon = 0.28;

    bool water = uv.y < horizon;
    float y = water ? (2.0 * horizon - uv.y) : uv.y; // mirror for the lake
    float x = (uv.x - 0.5) * asp * 2.0;
    float h = y - horizon;                           // height above horizon

    // night sky
    vec3 col = mix(vec3(0.0, 0.03, 0.10), vec3(0.01, 0.0, 0.06), clamp(h * 1.6, 0.0, 1.0));

    // stars
    vec2 sp = vec2(x * 22.0, h * 30.0);
    vec2 id = floor(sp);
    float rnd = hash21(id);
    float star = step(0.955, rnd) * smoothstep(0.22, 0.0, length(fract(sp) - 0.5));
    col += vec3(0.8, 0.9, 1.0) * star * (0.5 + 0.5 * sin(t * (1.5 + rnd * 4.0) + rnd * 30.0));

    // aurora (uses height above horizon)
    col += aurora(x, h, t) * 0.95;

    // horizon glow
    col += vec3(0.0, 0.7, 0.5) * exp(-abs(h) * 9.0) * 0.18;

    if (water) {
        // dim, rippled reflection
        float rip = sin(uv.y * 160.0 + t * 1.5 + sin(x * 6.0 + t) * 2.0);
        col *= 0.80 + 0.15 * rip;
        col += vec3(0.0, 0.1, 0.25) * (1.0 - uv.y / horizon) * 0.4;
    }

    // dark mountain silhouette on the horizon
    float mountain = 0.012 + 0.012 * sin(x * 2.50) * sin(x * 11.0 + 1.0) + 0.01;
    float line = smoothstep(0.004, -0.012, abs(uv.y - horizon) - max(mountain+0.004, 0.0));
    float up = step(horizon, uv.y);
    col = mix(col, vec3(0.0, 0.0, 0.02), line * up);

    col *= 1.0 - 0.3 * dot(uv - 0.5, uv - 0.5) * 2.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.25), 1.0);
}
