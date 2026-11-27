// Mirror corridor — enhanced
// Converted for ShaderFun (Nintendo Switch, GLSL ES 2.0)
// Robot removed, mirror reflection and lighting restored
// Added: moving spotlight, distance fog, enhanced palette

precision highp float;

uniform vec3  iResolution;
uniform float iTime;

float time;
float scroll;
float wc_scale = 0.3;
float wlen = 15.0;

// --- Rotation matrices ---
mat3 rotateXMat(float a) {
    return mat3(1.0, 0.0, 0.0,
                0.0, cos(a), -sin(a),
                0.0, sin(a), cos(a));
}

mat3 rotateYMat(float a) {
    return mat3(cos(a), 0.0, -sin(a),
                0.0, 1.0, 0.0,
                sin(a), 0.0, cos(a));
}

// --- Circle intersection ---
vec2 intersectCircle(vec2 ro, vec2 rd) {
    float a = dot(rd, rd);
    float b = 2.0 * dot(rd, ro);
    float ds = b * b - 4.0 * a * (dot(ro, ro) - 1.0);
    if (ds < 0.0) return vec2(1e3);
    return ((-b - sqrt(ds) * vec2(-1.0, 1.0))) / (2.0 * a);
}

// --- Unit square interval ---
vec2 unitSquareInterval(vec2 ro, vec2 rd) {
    vec2 slabs0 = (vec2(+1.0) - ro) / rd;
    vec2 slabs1 = (vec2(-1.0) - ro) / rd;
    vec2 mins = min(slabs0, slabs1);
    vec2 maxs = max(slabs0, slabs1);
    return vec2(max(mins.x, mins.y), min(maxs.x, maxs.y));
}

// --- Enhanced palette ---
// Rich cycling through warm/cool with position variation
vec3 squaresColours(vec2 p) {
    p += vec2(time * 0.15);

    // Three palette anchors: warm orange, magenta, deep blue
    vec3 c1 = vec3(1.0, 0.35, 0.1) * 1.8;
    vec3 c2 = vec3(1.0, 0.15, 0.55) * 1.2;
    vec3 c3 = vec3(0.15, 0.25, 0.9) * 1.0;

    // Layer 1: main hue wave (warmer at top, cooler at bottom)
    float wave1 = 0.5 + 0.5 * cos(p.x * 8.0 + p.y * 2.0 + sin(p.y * 3.0));
    vec3 base = mix(c1, c2, wave1);

    // Layer 2: high-frequency accent (adds sparkle)
    float wave2 = 0.5 + 0.5 * cos(p.x * 32.0 - p.y * 14.0 + time * 0.8);
    base = mix(base, c3, pow(wave2, 3.0) * 0.4);

    // Layer 3: bright highlights
    float l = pow(0.5 + 0.5 * cos(p.x * 7.0 + cos(p.y) * 8.0) * sin(p.y * 2.0), 4.0) * 2.0;
    vec3 highlight = c1 * l * 0.8;

    // Layer 4: twinkling sparkles
    float sparkle = pow(0.5 + 0.5 * sin(p.x * 40.0 + p.y * 25.0), 30.0) * 2.0;
    highlight += vec3(1.0, 0.9, 0.7) * sparkle;

    return base * 0.7 + highlight;
}

vec3 squaresTex(vec2 p, float border) {
    float sm = 0.02;
    vec2 res = vec2(8.0);
    vec2 ip = floor(p * res) / res;
    vec2 fp = fract(p * res);
    float m = 1.0 - max(smoothstep(border - sm, border, abs(fp.x - 0.5)),
                        smoothstep(border - sm, border, abs(fp.y - 0.5)));
    m += 1.0 - smoothstep(0.0, 0.56, distance(fp, vec2(0.5)));
    return m * squaresColours(ip);
}

// --- Room with enhanced lighting ---
vec3 room(vec3 ro, vec3 rd, out vec3 rp, out vec3 n, out float dist) {
    vec2 box_size = vec2(1.0, 5.0 + 3.0 / 8.0);
    
    // Wrap Z so columns repeat
    vec3 wro = ro;
    wro.z = mod(ro.z + 2.5, 5.0) - 2.5;
    
    vec2 cp = vec2(0.0);
    vec2 ct = vec2(1e3);
    
    for (int i = 0; i < 4; i++) {
        float cr = 0.03;
        vec2 tcp = vec2(2.5 / 8.0 * float(-1), float(i) - 2.0 + 0.5 / 8.0);
        vec2 tct = intersectCircle((wro.xz - tcp) / cr, rd.xz / cr);
        if (tct.y > 0.0 && tct.y < ct.y) { ct = tct; cp = tcp; }
    }
    for (int i = 0; i < 4; i++) {
        float cr = 0.03;
        vec2 tcp = vec2(2.5 / 8.0 * float(+1), float(i) - 2.0 + 0.5 / 8.0);
        vec2 tct = intersectCircle((wro.xz - tcp) / cr, rd.xz / cr);
        if (tct.y > 0.0 && tct.y < ct.y) { ct = tct; cp = tcp; }
    }
    
    ct.y = max(0.0, ct.y);
    
    vec3 ci = ro + rd * ct.y;
    vec2 cu = vec2(atan(ci.z - cp.y, ci.x - cp.x) / 3.1415926 * 0.5, (ci.y + 0.5 / 8.0) * 4.0);
    
    float wt = max(0.0, unitSquareInterval(ro.xy * box_size, rd.xy * box_size).y);
    float t = min(ct.y, wt);
    dist = t;
    
    rp = ro + rd * (t - 1e-4);
    
    n.z = 0.0;
    if (abs(rp.x * box_size.x) > abs(rp.y * box_size.y))
        n.xy = vec2(rp.x / abs(rp.x), 0.0);
    else
        n.xy = vec2(0.0, rp.y / abs(rp.y));
    
    if (ct.y < wt) {
        n.y = 0.0;
        n.xz = normalize(rp.xz - ci.xz);
    }
    
    float l = 1.0 - smoothstep(0.0, 3.0, abs(rp.z - ro.z));
    
    vec3 wc = mix(squaresTex(rp.zy + vec2(0.0, 0.5 / 8.0), 0.5),
                  squaresTex(rp.xz, 0.44),
                  step(0.999 / box_size.y, abs(rp.y)));
    vec3 cc = squaresTex(cu, 0.45) + 0.8 * vec3(smoothstep(0.83 / 5.0, 0.86 / 5.0, abs(rp.y)));
    
    return l * mix(cc, wc, step(wt, t));
}

// --- Moving spotlight ---
// The spotlight travels along the corridor over time
vec3 spotlight(vec3 rp) {
    // Light position travels along Z at a different rate from the camera
    float lightZ = -2.0 + mod(time * 0.5, 8.0);
    float lightY = 0.3 + sin(time * 0.7) * 0.3;
    float lightX = sin(time * 0.3) * 0.4;

    vec3 lightPos = vec3(lightX, lightY, lightZ);
    float lightDist = distance(rp, lightPos);

    // Warm point light with falloff
    vec3 lightCol = vec3(1.0, 0.85, 0.6);
    float intensity = 1.0 / (1.0 + lightDist * lightDist * 0.3);

    // Directional highlight (brighter when light is "above" the point)
    float h = max(0.0, 0.5 - (rp.y - lightY) * 0.5);

    return lightCol * intensity * (0.3 + 0.7 * h) * 2.0;
}

vec3 scene(vec2 p) {
    float camZPhase = sin(time * 0.3);
    float orbitPhase = sin(time * 0.5 + 0.5);  // 90° phase shift for organic feel
    
    // Coupled camera: orbit and Z both driven by smooth sines
    mat3 cam = rotateXMat(cos(time * 0.2) * 0.1) * rotateYMat(orbitPhase * 0.8);
    float lt = mod(time * wc_scale, wlen) / wlen;
    
    float camZ = camZPhase * 1.2;
    
    vec3 ro = cam * vec3(0.0, -0.1 + lt * 0.15, 0.15 + lt * 0.2) + vec3(0.0, 0.0, camZ);
    vec3 rd = cam * vec3(p, -1.0);
    rd = normalize(rd);
    
    vec3 n, rp;
    float hitDist;
    vec3 c = room(ro, rd, rp, n, hitDist);
    
    vec3 spot = spotlight(rp);
    c += spot * 0.3;
    
    float fogFactor = 1.0 - smoothstep(0.0, 8.0, hitDist);
    c *= mix(0.4, 1.0, fogFactor);
    
    float flash = smoothstep(0.0, 0.05, lt) * (1.0 - smoothstep(0.9, 1.0, lt));
    float brightness = 0.85 + 0.3 * flash;
    
    vec3 shimmer = vec3(
        sin(p.x * 3.0 + time * 2.0) * 0.05,
        sin(p.y * 3.0 + time * 1.7) * 0.05,
        sin((p.x + p.y) * 3.0 + time * 2.3) * 0.05
    );
    
    return (c * brightness + shimmer) * 0.7;
}

void main() {
    time = iTime + 1.0;
    scroll = -15.0 + mod(time * wc_scale, wlen) * 2.0;

    vec2 uv = gl_FragCoord.xy / iResolution.xy;
    vec2 q = uv;
    vec2 t = uv * 2.0 - vec2(1.0);
    t.x *= iResolution.x / iResolution.y;

    vec3 col = scene(t.xy);

    // Vignette
    col *= 0.5 + 0.5 * pow(16.0 * q.x * q.y * (1.0 - q.x) * (1.0 - q.y), 0.1);

    gl_FragColor = vec4(col, 1.0);
}