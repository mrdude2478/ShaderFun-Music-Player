// Volumetric fractal tunnel
// Converted for ShaderFun (Nintendo Switch, GLSL ES 2.0)
// - Entry point and uniforms
// - Slight optimization: dropped one unused variable

precision highp float;

uniform vec3  iResolution;
uniform float iTime;

mat2 rot(float a) {
    float s = sin(a), c = cos(a);
    return mat2(c, s, -s, c);
}

vec3 path(float z) {
    return vec3(sin(z) * 0.5, cos(z * 0.5), z);
}

// Fractal orbit trap — 10-iteration IFS with animated trap
vec3 fractal(vec3 p) {
    float z = p.z * 0.1;
    p.z = abs(0.5 - fract(z));
    
    float m = 100.0;
    for (int i = 0; i < 10; i++) {
        p.xy *= rot(z);
        p = abs(p * 1.5) - 2.0;
        m = min(m, abs(p.y) + 0.5 * abs(0.5 - fract(p.x * 0.25 + iTime + float(i) * 0.1)));
    }
    m = exp(-4.0 * m) * 2.0;
    return vec3(p.xz * 2.0, m) * m;
}

// Tunnel SDF (inverted cylinder — inside is "solid")
float de(vec3 p) {
    p.xy -= path(p.z).xy;
    return -length(p.xy) + 0.25;
}

vec3 march(vec3 from, vec3 dir) {
    float d, td = 0.0;
    vec3 p, col = vec3(0.0);
    
    for (int i = 0; i < 80; i++) {
        p = from + dir * td;
        d = de(p);
        if (d < 0.001) break;
        td += d;
    }
    
    if (d < 0.1) {
        p -= 0.001 * dir;
        col = fractal(p) * exp(-0.7 * td * td) * smoothstep(0.3, 1.0, td);
    }
    
    return col;
}

// Camera lookat matrix
mat3 lookat(vec3 dir, vec3 up) {
    dir = normalize(dir);
    vec3 rt = normalize(cross(dir, normalize(up)));
    return mat3(rt, cross(rt, dir), dir);
}

void main() {
    vec2 uv = (gl_FragCoord.xy - iResolution.xy * 0.5) / iResolution.y;
    float t = iTime;
    
    vec3 from = path(t);
    vec3 fw = normalize(path(t + 0.5) - from);
    vec3 dir = normalize(vec3(uv, 1.0));
    dir = lookat(fw, vec3(0.0, 1.0, 0.0)) * dir;
    
    vec3 col = march(from, dir);
    
    gl_FragColor = vec4(col, 1.0);
}