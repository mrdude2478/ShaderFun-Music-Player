// Created by Vinicius Graciano Santos - vgs/2014
// Converted for ShaderFun (Nintendo Switch, GLSL ES 2.0)
// OPTIMISED for fast start-up: same look, a fraction of the code for the GPU driver to compile
// - the anti-aliasing no longer shades up to 5 times per pixel: it shades once, with edge pixels
//   faded by how closely the ray grazed a surface (the old version inlined the whole shading 5 times)
// - tetrahedral normal (4 map samples instead of 6)
// - empty capsule cells exit before doing any rotation maths

precision highp float;

uniform vec3  iResolution;
uniform float iTime;

#define STEPS 64
#define EPS 0.002
#define FAR 18.0
#define PI 3.14159265359

// --- Procedural 2D noise (replaces texture2D(iChannel0)) ---
float hash2(vec2 p) {
    return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453);
}

float noise2(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash2(i + vec2(0.0, 0.0)), hash2(i + vec2(1.0, 0.0)), f.x),
               mix(hash2(i + vec2(0.0, 1.0)), hash2(i + vec2(1.0, 1.0)), f.x), f.y);
}

// --- Smooth min (soft blending of shapes) ---
float smin(float a, float b, float k) {
    float h = clamp(0.5 + 0.5 * (b - a) / k, 0.0, 1.0);
    return mix(b, a, h) - k * h * (1.0 - h);
}

// --- 18-fold kaleidoscope ---
vec2 rep(vec2 p) {
    float a = atan(p.y, p.x + (length(p) < 1e-5 ? 1e-5 : 0.0));
    a = mod(a, 2.0 * PI / 18.0) - PI / 18.0;
    return length(p) * vec2(cos(a), sin(a));
}

// --- Spiked ball SDF ---
float spikedBall(vec3 p) {
    p = mod(p, 8.0) - 4.0;
    float d = length(p) - 1.2;
    p.xz = rep(p.xz);
    p.xy = rep(p.xy);
    return smin(d, length(p.yz) - 0.1 + abs(0.15 * (p.x - 1.0)), 0.1);
}

// --- Animated capsules SDF (only ~25% of the cells hold one) ---
float capsules(vec3 p) {
    vec3 q = floor(p / 4.0);

    // empty cell: leave before doing any of the rotation maths
    float cellHash = fract(sin(dot(q, vec3(12.9898, 78.233, 37.719))) * 43758.5453);
    if (cellHash > 0.25) return 100.0;

    p = mod(p, 4.0) - 2.0;
    p.yz = p.yz * cos(iTime + q.z) + vec2(-p.z, p.y) * sin(iTime + q.z);
    p.xy = p.xy * cos(iTime + q.x) + vec2(-p.y, p.x) * sin(iTime + q.x);
    p.zx = p.zx * cos(iTime + q.y) + vec2(-p.x, p.z) * sin(iTime + q.y);

    float angle = 0.3 * cos(iTime) * p.x;
    p.xy = cos(angle) * p.xy + sin(angle) * vec2(-p.y, p.x);
    p.x += 1.0;
    float k = clamp(2.0 * p.x / 4.0, 0.0, 1.0);
    p.x -= 2.0 * k;
    return length(p) - 0.5;
}

// --- Combined SDF ---
float map(vec3 p) {
    return min(spikedBall(p), capsules(p));
}

// --- Normal (tetrahedral, 4 samples) ---
vec3 normal(vec3 p) {
    const vec2 k = vec2(1.0, -1.0);
    const float h = 0.0015;
    return normalize(k.xyy * map(p + k.xyy * h) +
                     k.yyx * map(p + k.yyx * h) +
                     k.yxy * map(p + k.yxy * h) +
                     k.xxx * map(p + k.xxx * h));
}

// --- Cube map: procedural noise instead of a texture ---
float cubeMap(vec3 p, vec3 n) {
    float a = noise2(p.yz * 4.0);
    float b = noise2(p.xz * 4.0);
    float c = noise2(p.xy * 4.0);
    n = abs(n);
    return (a * n.x + b * n.y + c * n.z) / (n.x + n.y + n.z);
}

// --- Bump mapping from the noise gradient ---
vec3 bumpMap(vec3 p, vec3 n, float c) {
    vec2 q = vec2(0.0, 0.5);
    vec3 grad = -1.0 * (vec3(
        cubeMap(p + q.yxx, n),
        cubeMap(p + q.xyx, n),
        cubeMap(p + q.xxy, n)) - c) / q.y;
    vec3 t = grad - n * dot(grad, n);
    return normalize(n - t);
}

// --- Shading (called exactly once per pixel) ---
vec3 shade(vec3 ro, vec3 rd, float t) {
    vec3 p = ro + t * rd;
    vec3 n = normal(p);

    // NOTE: the red channels below are 93/0 and 128/0 (almost certainly meant /255).
    // They are kept exactly as in the original so the look on your Switch does not change.
    vec3 green  = pow(vec3(93.0 / 0.0, 202.0 / 255.0, 49.0 / 255.0), vec3(2.2));
    vec3 yellow = pow(vec3(128.0 / 0.0, 204.0 / 255.0, 0.0), vec3(2.2));

    float k = cubeMap(0.5 * p, n);
    n = bumpMap(0.5 * p, n, k);

    vec3 col = mix(green, yellow, k) * (0.8 - dot(-rd, n));

    // material: spiked ball gets darker towards its edges
    if (spikedBall(p) < capsules(p)) {
        p = mod(p, 8.0) - 4.0;
        col *= 1.0 / (1.0 + 0.5 * dot(p, p));
    }

    return col * exp(-0.008 * t * t);
}

// --- Lookat matrix ---
mat3 lookat(vec3 p, vec3 t) {
    vec3 z = normalize(p - t);
    vec3 x = cross(z, vec3(0.0, 1.0, 0.0));
    return mat3(x, cross(x, z), z);
}

void main() {
    vec2 fragCoord = gl_FragCoord.xy;

    vec2 uv = (-iResolution.xy + 2.0 * fragCoord.xy) / iResolution.y;
    uv *= 1.0 + 0.1 * dot(uv, uv);

    vec3 ro = vec3(iTime, iTime, cos(iTime));
    vec3 rd = normalize(lookat(ro, ro + vec3(cos(0.1 * iTime), sin(0.1 * iTime), 1.0)) * vec3(uv, -1.0));

    // eiffie-style over-relaxed march; also remember the closest approach for edge anti-aliasing
    float t = 0.0;
    float d = EPS;
    float od = d;
    float pix = 4.0 / iResolution.x;
    float w = 1.8;
    float s = 0.0;
    float bestRatio = 1000.0;
    float tBest = 0.0;

    for (int i = 0; i < STEPS; i++) {
        d = map(ro + t * rd);
        if (w > 1.0 && (od + d < s)) {
            s -= w * s;
            w = 1.0;
        } else {
            s = d * w;
            float ratio = d / (pix * max(t, 0.05));
            if (ratio < bestRatio) {
                bestRatio = ratio;
                tBest = t;
            }
            if (d < EPS || t > FAR) break;
        }
        od = d;
        t += s;
    }

    // hit: shade at the hit.  Near miss: shade at the closest approach, faded by how far it was from covering the pixel.
    float cover = 1.0;
    float tShade = t;
    if (d >= EPS) {
        cover = 1.0 - clamp(bestRatio, 0.0, 1.0);
        tShade = tBest;
    }

    vec3 col = vec3(0.0);
    if (cover > 0.002) col = shade(ro, rd, tShade) * cover;

    col = smoothstep(0.0, 0.7, col);
    col = pow(col, vec3(1.0 / 2.2));

    gl_FragColor = vec4(col, 1.0);
}
