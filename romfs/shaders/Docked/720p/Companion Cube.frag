// Companion Cube Remix - @christinacoffin (c) All Rights Reserved.
// Converted for ShaderFun (Nintendo Switch, GLSL ES 2.0)
// - Removed iMouse dependency (hardcoded default)
// OPTIMISED for fast start-up: same look, far less code for the GPU driver to compile
// - the heart shape computes only the channel that is actually used, and its heartbeat pulse is worked out once per frame
// - the texture function was copied 10 times (3 hearts each) by the bump mapping: now 5 full copies, and the
//   very fine grain (1% weight) uses a light version without hearts
// - the texture value at the hit point is shared between the bump map and the colouring
// - in the bump taps, a nudge along one axis only changes two of the three heart projections:
//   the third is reused (9 heart lookups instead of 12)

precision highp float;

uniform vec3  iResolution;
uniform float iTime;

#define PARALLAX_SCALE 0.2
#define OFFSET_SCALE 4.0
#define BUMP_STRENGTH 0.21
#define BUMP_WIDTH 0.004

const float texscl = 2.5;

#define ITR 70
#define FAR 15.0
#define time iTime

// the heartbeat pulse, worked out once per frame (in main) instead of in every heart lookup
float g_ss0;
float g_phase;
float g_decay;

// --- Helpers ---
mat2 mm2(in float a) {
    float c = cos(a), s = sin(a);
    return mat2(c, -s, s, c);
}

float hash(vec2 x) {
    return fract(cos(dot(x.xy, vec2(2.31, 53.21)) * 124.123) * 412.0);
}

// length4 (4-norm), used for the "squircle" companion cube shape
float length4(in vec3 p) {
    p = p * p;
    p = p * p;
    return pow(p.x + p.y + p.z, 1.0 / 4.0);
}

// --- SDF ---
float map(vec3 p, float sdfsw) {
    float d = mix(length(p) - 1.1, length4(p) - 1.0, sdfsw - 0.3);
    d = min(d, -(length4(p) - 4.0));
    return d * 0.95;
}

// --- March ---
float march(in vec3 ro, in vec3 rd, float sdfsw) {
    float precis = 0.001;
    float h = precis * 2.0;
    float d = 0.0;
    for (int i = 0; i < ITR; i++) {
        if (abs(h) < precis || d > FAR) break;
        d += h;
        h = map(ro + rd * d, sdfsw);
    }
    return d;
}

// --- Normal ---
vec3 normal(in vec3 p, float sdfsw) {
    vec2 e = vec2(-1.0, 1.0) * 0.005;
    return normalize(
        e.yxx * map(p + e.yxx, sdfsw) +
        e.xxy * map(p + e.xxy, sdfsw) +
        e.xyx * map(p + e.xyx, sdfsw) +
        e.yyy * map(p + e.yyy, sdfsw)
    );
}

// --- Cells pattern (from TekF) ---
float cells(in vec3 p) {
    p = fract(p / 2.0) * 2.0;
    p = min(p, 2.0 - p);
    return 1.0 - min(length(p), length(p - 1.0));
}

// --- Heart mapping (from iq): only the red channel is ever used, so only that is computed ---
float heartX(in vec2 p) {
    p.y -= 0.25;

    float ss = 1.0 + g_ss0 * 0.5 * sin(g_phase + p.y * 0.5) * g_decay;
    p *= vec2(0.5, 1.5) + ss * vec2(0.5, -0.5);

    float a = atan(p.x, p.y) / 3.141593;
    float r = length(p);
    float h = abs(a);
    float d = (13.0 * h - 22.0 * h * h + 10.0 * h * h * h) / (6.0 - 5.0 * h);

    float s = 0.8 * (0.5 + 0.5 * pow(1.0 - clamp(r / d, 0.0, 1.0), 0.1));
    return s * smoothstep(-0.01, 0.01, d - r) * ss;
}

// --- The three triplanar heart lookups for a point q (already scaled by texscl) ---
vec3 hearts(in vec3 q) {
    return vec3(heartX(q.xy * 1.1), heartX(q.zy * 1.1), heartX(q.xz * 1.1));
}

// --- Texture from the hearts h (xy, zy, xz projections) and the cells pattern at q ---
float texH(in vec3 q, in vec3 h) {
    float heartMask = clamp(max(max(h.x, h.y), h.z) + h.y + h.z * 0.333, 0.0, 1.0);
    float rz = cells(q) + cells(q * 0.375) / -0.165;       // two octaves of cells
    return clamp(heartMask + (rz * rz) * 4.95, 0.0, 1.0) * 2.73 - 1.0 - heartMask;
}

// --- Main texture function (triplanar heart + cells) ---
float tex(vec3 p) {
    vec3 q = p * texscl;
    return texH(q, hearts(q));
}

// --- Light version without hearts, for the very fine grain (1% weight) ---
float texLite(vec3 p) {
    p *= texscl;
    float rz = cells(p) + cells(p * 0.375) / -0.165;
    return clamp((rz * rz) * 4.95, 0.0, 1.0) * 2.73 - 1.0;
}

// --- Parallax position ---
vec3 prlpos(in vec3 p, in vec3 n, in vec3 rd) {
    vec3 tgt = n * dot(rd, n) - rd;
    tgt /= (abs(dot(tgt, rd))) + OFFSET_SCALE;
    p += tgt * tex(p) * PARALLAX_SCALE;
    return p;
}

// --- Bump mapping (also hands back the plain texture value at p for the colouring) ---
vec3 bump(in vec3 p, in vec3 n, in float ds, out float tex0) {
    float e = BUMP_WIDTH * sqrt(ds) * 0.5;
    float es = e * texscl;                                  // the same nudge, in the scaled space the hearts live in
    vec3 q = p * texscl;

    vec3 h0 = hearts(q);
    tex0 = texH(q, h0);
    float n0 = tex0 + texLite(p * 20.0) * 0.01;

    // nudge along x: the zy projection does not change
    vec3 qx = q + vec3(es, 0.0, 0.0);
    float bx = texH(qx, vec3(heartX(qx.xy * 1.1), h0.y, heartX(qx.xz * 1.1))) + texLite((p + vec3(e, 0.0, 0.0)) * 20.0) * 0.01;
    // nudge along y: the xz projection does not change
    vec3 qy = q + vec3(0.0, es, 0.0);
    float by = texH(qy, vec3(heartX(qy.xy * 1.1), heartX(qy.zy * 1.1), h0.z)) + texLite((p + vec3(0.0, e, 0.0)) * 20.0) * 0.01;
    // nudge along z: the xy projection does not change
    vec3 qz = q + vec3(0.0, 0.0, es);
    float bz = texH(qz, vec3(h0.x, heartX(qz.zy * 1.1), heartX(qz.xz * 1.1))) + texLite((p + vec3(0.0, 0.0, e)) * 20.0) * 0.01;

    vec3 d = vec3(bx - n0, by - n0, bz - n0) / e;
    vec3 tgd = d - n * dot(n, d);
    return normalize(n - tgd * BUMP_STRENGTH * 2.0 / ds);
}

void main() {
    vec2 fragCoord = gl_FragCoord.xy;

    // heartbeat pulse, once per frame
    float tt = mod(iTime, 1.5) / 1.5;
    g_ss0 = pow(tt, 0.2) * 0.5 + 0.5;
    g_phase = tt * 6.2831 * 3.0;
    g_decay = exp(-tt * 4.0);

    vec2 bp = fragCoord.xy / iResolution.xy * 2.0 - 1.0;
    vec2 p = bp;
    p.x *= iResolution.x / iResolution.y;

    // Hardcoded "mouse" position (no iMouse on ShaderFun)
    vec2 mo = vec2(0.4, -0.25);
    mo.x *= iResolution.x / iResolution.y;

    mo.y = 0.425;
    mo.y += (0.5 * abs(sin(iTime))) - 0.15;

    p.x += mo.x;
    float sdfsw = mo.y * 4.0;

    vec3 ro = vec3(0.0, 0.0, 4.0);
    vec3 rd = normalize(vec3(p, -3.0 + sin(time * 0.9 + sin(time))));

    mat2 mx = mm2(time * 0.1 + sin(time * 0.4) - 0.2);
    mat2 my = mm2(time * 0.07 + cos(time * 0.33) - 0.1);
    ro.xz *= mx; rd.xz *= mx;
    ro.xy *= my; rd.xy *= my;

    float rz = march(ro, rd, sdfsw);

    vec3 col = vec3(0.0);

    if (rz < FAR) {
        vec3 pos = ro + rz * rd;
        vec3 nor = normal(pos, sdfsw);
        pos = prlpos(pos, nor, rd);
        float d = distance(ro, pos);
        float tx;
        nor = bump(pos, nor, d, tx);

        vec3 ligt = normalize(vec3(-0.5, 0.5, -0.3));
        float dif = clamp(dot(nor, ligt), 0.0, 1.0);
        float bac = clamp(dot(nor, normalize(vec3(-ligt))), 0.0, 1.0);
        float spe = pow(clamp(dot(reflect(rd, nor), ligt), 0.0, 1.0), 10.0);
        float fre = pow(clamp(1.0 + dot(nor, rd), 0.0, 1.0), 2.0);

        vec3 brdf = vec3(0.3);
        brdf += bac * vec3(0.3);
        brdf += dif * 0.5;

        col = sin(vec3(1.5 + mo.x * 0.4, 2.2 + mo.x * 0.25, 2.7) + tx * 1.2 + 4.2) * 0.6 + 0.55;
        col = col * brdf + spe * 0.5 / sqrt(rz) + 0.25 * fre;

        col = mix(col, vec3(0.0), clamp(exp(rz * 0.43 - 4.0), 0.0, 1.0));
    }

    col.x *= col.z;
    col.xyz = col.zxy;

    col = clamp(col * 1.05, 0.0, 1.0);
    col *= pow(smoothstep(0.0, 0.2, (bp.x + 1.0) * (bp.y + 1.0) * (bp.x - 1.0) * (bp.y - 1.0)), 0.3);
    col *= smoothstep(3.9, 0.5, sin(p.y * 0.5 * iResolution.y + time * 10.0)) + 0.1;
    col -= hash(col.xy + p.xy) * 0.025;

    gl_FragColor = vec4(col, 1.0);
}
