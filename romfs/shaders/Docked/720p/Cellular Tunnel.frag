// Cellular Tiled Tunnel
// Converted for ShaderFun (Nintendo Switch, GLSL ES 2.0)
// OPTIMISED for fast start-up: same look, much less code for the GPU driver to compile
// - the triplanar noise is sampled ONCE per point and shared by the bump map and the colour
//   (it used to be recomputed 5 times), and it samples a fixed integer z, so it is a 2D lookup (half the hashing)
// - the three curvature probes share one centre sample, and two of them are merged
// - 4 AO taps instead of 6, as a long loop with a float exit (short loops get unrolled, copying the scene function)
// - the normal and the fine curvature probe use the very same four sample points: computed once
// - the cell colour id reuses the sphere distances instead of a second copy of the tile code

precision highp float;

uniform vec3  iResolution;
uniform float iTime;

#define PI 3.14159265358979
#define FAR 50.0

// --- Procedural noise ---
float hash3(vec3 p) {
    p = fract(p * 0.3183099 + vec3(0.1, 0.2, 0.3));
    p *= 17.0;
    return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
}

// value noise on the plane z = (integer): identical to noise3(vec3(x, z)) but with 4 hashes instead of 8
float nz(vec2 x, float z) {
    vec2 p = floor(x);
    vec2 f = fract(x);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash3(vec3(p, z)),                  hash3(vec3(p + vec2(1.0, 0.0), z)), f.x),
               mix(hash3(vec3(p + vec2(0.0, 1.0), z)), hash3(vec3(p + vec2(1.0, 1.0), z)), f.x), f.y);
}

mat2 rot2(float a) {
    float c = cos(a); float s = sin(a);
    return mat2(c, s, -s, c);
}

// --- Triplanar noise, split in two so the three samples can be reused with different blend weights ---
vec3 triSample(in vec3 p, float scale) {
    return vec3(nz(p.yz * scale, 1.0), nz(p.zx * scale, 2.0), nz(p.xy * scale, 3.0));
}

float triBlend(in vec3 abc, in vec3 n) {
    n = max((abs(n) - 0.2) * 7.0, vec3(0.001));
    n /= (n.x + n.y + n.z);
    float v = dot(abc, n);
    return v * v;
}

// --- Sphere distance (tile helper) ---
float drawSphere(in vec3 p) {
    p = fract(p) - 0.5;
    return dot(p, p);
}

// --- The four sphere distances of a tile ---
vec4 cellDist(in vec3 p) {
    vec4 d;
    d.x = drawSphere(p - vec3(0.81, 0.62, 0.53));
    p.xy = vec2(p.y - p.x, p.y + p.x) * 0.7071;
    d.y = drawSphere(p - vec3(0.39, 0.2, 0.11));
    p.yz = vec2(p.z - p.y, p.z + p.y) * 0.7071;
    d.z = drawSphere(p - vec3(0.62, 0.24, 0.06));
    p.xz = vec2(p.z - p.x, p.z + p.x) * 0.7071;
    d.w = drawSphere(p - vec3(0.2, 0.82, 0.64));
    return d;
}

// --- Cellular tile (fast Voronoi emulation) ---
float cellTile(in vec3 p) {
    vec4 d = cellDist(p);
    vec4 v;
    v.xy = min(d.xz, d.yw);
    v.z = min(max(d.x, d.y), max(d.z, d.w));
    v.w = max(v.x, v.y);
    return (min(v.z, v.w) - min(v.x, v.y)) * 2.66;
}

// --- Cell ID for colouring: which of the four spheres is nearest ---
int cellTileID(in vec4 d) {
    int id = 1;
    float m = d.x;
    if (d.y < m) { id = 2; m = d.y; }
    if (d.z < m) { id = 3; m = d.z; }
    if (d.w < m) { id = 4; }
    return id;
}

// --- Tunnel path ---
vec2 path(in float z) {
    float s = sin(z / 24.0) * cos(z / 16.0);
    return vec2(s * 9.0, 0.0);
}

// --- Tunnel SDF ---
float map(vec3 p) {
    float sf = cellTile(p / 2.5);
    p.xy -= path(p.z);
    return 1.0 - length(p.xy * vec2(0.5, 0.7071)) + (0.5 - sf) * 0.35;
}

// --- Raymarch ---
float trace(in vec3 ro, in vec3 rd) {
    float t = 0.0, h;
    for (int i = 0; i < 84; i++) {
        h = map(ro + rd * t);
        if (abs(h) < 0.002 * (t * 0.125 + 1.0) || t > FAR) break;
        t += h * 0.8;
    }
    return min(t, FAR);
}

// --- Texture bump mapping: reuses the noise samples at p for the colour afterwards ---
vec3 doBumpMap(in vec3 p, in vec3 n, float bf, out vec3 abc0) {
    const float e = 0.001;
    const float scale = 4.0;

    abc0 = triSample(p, scale);
    float c0 = triBlend(abc0, n);
    vec3 g = vec3(triBlend(triSample(p - vec3(e, 0.0, 0.0), scale), n),
                  triBlend(triSample(p - vec3(0.0, e, 0.0), scale), n),
                  triBlend(triSample(p - vec3(0.0, 0.0, e), scale), n));
    g = (g - vec3(c0)) / e;
    g -= n * dot(n, g);

    return normalize(n + g * bf);
}

// --- Ambient occlusion (4 taps), written as a long loop with a float exit so the driver does not unroll it ---
float calculateAO(in vec3 p, in vec3 n) {
    float ao = 0.0, l;
    const float maxDist = 2.0;
    float fi = 1.0;

    for (int i = 0; i < 24; i++) {
        l = (fi * 0.75 + fract(cos(fi) * 45758.5453) * 0.25) / 4.0 * maxDist;
        ao += (l - map(p + n * l)) / (1.0 + l);
        fi += 1.0;
        if (fi * fi > 20.0) break;
    }

    return clamp(1.0 - ao / 4.0, 0.0, 1.0);
}

// --- Curvature (Nimitz) from four taps and the centre sample ---
float curve(in vec3 p, in float w, in float c0) {
    vec2 e = vec2(-1.0, 1.0) * w;
    float t1 = map(p + e.yxx), t2 = map(p + e.xxy);
    float t3 = map(p + e.xyx), t4 = map(p + e.yyy);
    return 0.125 / (w * w) * (t1 + t2 + t3 + t4 - 4.0 * c0);
}

// --- Main ---
void main() {
    vec2 fragCoord = gl_FragCoord.xy;

    vec2 uv = (fragCoord - iResolution.xy * 0.5) / iResolution.y;

    // Camera setup
    vec3 lookAt = vec3(0.0, 0.0, iTime * 6.0);
    vec3 camPos = lookAt + vec3(0.0, 0.1, -0.5);

    vec3 light_pos = camPos + vec3(0.0, 0.125, 4.125);
    vec3 light_pos2 = camPos + vec3(0.0, 0.0, 8.0);

    lookAt.xy += path(lookAt.z);
    camPos.xy += path(camPos.z);
    light_pos.xy += path(light_pos.z);
    light_pos2.xy += path(light_pos2.z);

    float FOV = PI / 3.0;
    vec3 forward = normalize(lookAt - camPos);
    vec3 right = normalize(vec3(forward.z, 0.0, -forward.x));
    vec3 up = cross(forward, right);

    vec3 rd = normalize(forward + FOV * uv.x * right + FOV * uv.y * up);

    // Camera swivel (rotation based on path)
    rd.xy = rot2(path(lookAt.z).x / 32.0) * rd.xy;

    // Trace
    float t = trace(camPos, rd);
    vec3 sceneCol = vec3(0.0);

    if (t < FAR) {
        vec3 sp = t * rd + camPos;
        // four taps around the point: they give both the surface normal and the fine curvature
        const vec2 k = vec2(1.0, -1.0);
        const float hP = 0.0125;
        float c0 = map(sp);
        float q1 = map(sp + k.xyy * hP);
        float q2 = map(sp + k.yyx * hP);
        float q3 = map(sp + k.yxy * hP);
        float q4 = map(sp + k.xxx * hP);
        vec3 sn = normalize(k.xyy * q1 + k.yyx * q2 + k.yxy * q3 + k.xxx * q4);
        float cvFine = 0.125 / (hP * hP) * (q1 + q2 + q3 + q4 - 4.0 * c0);

        // Bump mapping (also hands back the noise samples at sp for the colour below)
        vec3 abc;
        sn = doBumpMap(sp, sn, 0.02, abc);

        // AO
        float ao = calculateAO(sp, sn);

        // Lights
        vec3 ld = light_pos - sp;
        vec3 ld2 = light_pos2 - sp;
        float lDdist = max(length(ld), 0.001);
        float lDdist2 = max(length(ld2), 0.001);
        ld /= lDdist;
        ld2 /= lDdist2;

        float atten = 1.0 / (1.0 + lDdist * 0.125 + lDdist * lDdist * 0.05);
        float atten2 = 1.0 / (1.0 + lDdist2 * 0.125 + lDdist2 * lDdist2 * 0.05);

        float ambience = 0.75;
        float diff = max(dot(sn, ld), 0.0);
        float diff2 = max(dot(sn, ld2), 0.0);
        float spec = pow(max(dot(reflect(-ld, sn), -rd), 0.0), 32.0);
        float spec2 = pow(max(dot(reflect(-ld2, sn), -rd), 0.0), 32.0);

        // broad curvature for the shading
        float cvBig = curve(sp, 0.125, c0);
        float crv = clamp(cvBig * 0.5 + 0.5, 0.0, 1.0);

        vec3 texCol = vec3(triBlend(abc, sn));
        texCol = min(texCol * 1.5, vec3(1.0));

        int id = cellTileID(cellDist(sp / 2.5));
        if (id == 4) texCol = texCol * vec3(0.8, 0.6, 0.4);
        if (id == 3) texCol = texCol * 0.5 + texCol * vec3(0.5, 0.35, 0.2);

        float shading = crv * 0.75 + 0.25;

        sceneCol = (texCol * (diff + ambience + spec) + spec * vec3(0.7, 0.9, 1.0)) * atten;
        sceneCol += (texCol * (diff2 + ambience + spec2) + spec2 * vec3(0.7, 0.9, 1.0)) * atten2;

        sceneCol *= shading * ao;

        // Surface lines (curvature-based)
        sceneCol *= clamp(abs(cvFine) * 0.4, 0.0, 1.0) * 0.5 + 1.0;
        sceneCol *= 1.0 - smoothstep(0.0, 4.0, abs(cvFine)) * vec3(0.82, 0.85, 0.88);
    }

    gl_FragColor = vec4(sqrt(clamp(sceneCol, 0.0, 1.0)), 1.0);
}
