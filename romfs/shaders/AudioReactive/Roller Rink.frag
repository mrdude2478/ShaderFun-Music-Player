// Roller Rink - a mirror ball scattering rings of light across a glossy rink floor
// The floor and the wall are covered in rings of light spots turning in opposite directions.
// Each ring follows its own slice of the spectrum, bass makes the ball and the neon strips glow.
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
uniform sampler2D iChannel0; // Waveform
varying vec2 vUV;

// ---- audio tuning ----
#define GAIN 5.0
#define CURVE 0.75
#define TAU 6.28318530718

float spec(float x) { return texture2D(iChannel1, vec2(clamp(x, 0.0, 0.99), 0.0)).r; }
float lvl(float x) { return pow(clamp(spec(x) * GAIN, 0.0, 1.0), CURVE); }

float getBass() {
    float s = 0.0;
    for (int i = 0; i < 5; i++) s += spec(float(i) / 50.0);
    return pow(clamp(s * 0.2 * GAIN, 0.0, 1.0), CURVE);
}
float getTreble() {
    float s = 0.0;
    for (int i = 0; i < 6; i++) s += spec(0.5 + float(i) * 0.08);
    return pow(clamp(s / 6.0 * GAIN, 0.0, 1.0), CURVE);
}

float hash21(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }

vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

// rings of square light spots around the point q (K rings per unit of distance)
vec3 spots(vec2 q, float K, float t, float treble) {
    float r = length(q);
    float a = atan(q.y, q.x);
    float rc = r * K;
    float ri = floor(rc);
    float rf = fract(rc) - 0.5;
    float rmid = (ri + 0.5) / K;
    float n = max(floor(TAU * rmid * K), 6.0);
    float dirn = mod(ri, 2.0) * 2.0 - 1.0;
    float rot = t * (0.16 + 0.02 * ri) * dirn;
    float ac = (a + rot) / TAU * n;
    float ai = mod(floor(ac), n);
    float af = fract(ac) - 0.5;

    float cs = TAU * rmid / n;
    float dx = af * cs;
    float dy = rf / K;
    float h = hash21(vec2(ai, ri));

    float qq = clamp(ri / 10.0 + (h - 0.5) * 0.10, 0.0, 1.0);
    float level = clamp(lvl(0.01 + 0.60 * qq * qq) * (1.0 + 1.0 * qq), 0.0, 1.2);

    float sz = 0.40 * min(cs, 1.0 / K);
    float d = mix(max(abs(dx), abs(dy)), length(vec2(dx, dy)), 0.30);
    float spot = smoothstep(sz, sz * 0.70, d);
    float halo = exp(-d / sz * 1.8) * 0.30;

    float lit = step(0.18, h);
    float flick = 0.70 + 0.30 * sin(t * (1.0 + h * 3.0) + h * 40.0);
    vec3 c = neon(0.88 + ri * 0.06 + h * 0.18 + t * 0.02);
    float glitter = pow(max(0.0, sin(t * (2.0 + h * 5.0) + h * 70.0)), 30.0) * level * (0.5 + treble * 2.0);
    return (c * (spot * 0.95 + halo) * (0.07 + 1.7 * level) * flick + vec3(1.0) * glitter * spot) * lit;
}

void main() {
    float asp = iResolution.x / iResolution.y;
    vec2 uv = vUV;
    float t = iTime;
    float bass = getBass();
    float treble = getTreble();

    float hz = 0.42;                                              // where the floor meets the wall
    vec2 bc = vec2(0.0, 0.84);                                    // the mirror ball, hanging near the top
    vec3 col;

    if (uv.y > hz) {
        // ---------- wall ----------
        float h = (uv.y - hz) / (1.0 - hz);
        col = mix(vec3(0.07, 0.0, 0.12), vec3(0.0, 0.0, 0.04), smoothstep(0.0, 0.9, h));

        vec2 w = vec2((uv.x - 0.5) * asp, uv.y - bc.y);
        col += spots(w, 8.0, t, treble) * smoothstep(1.7, 0.4, length(w)) * 0.9;
        
    // Smooth waveform peaks
    float wave = 0.0;
    for (int i = 0; i < 12; i++) {
    	float offset = (float(i) - 5.5) / 256.0;  // window spans ±5.5/256 ≈ ±2% of waveform
    	wave += texture2D(iChannel0, vec2(uv.x + offset, 0.2)).r;
    }
    wave /= 12.0;

    float wy = max(hz + 0.002, (hz + 0.002) + wave * 0.24);
    float dist = abs(uv.y - wy);

    // --- Glow stack: core + mid glow + wide halo ---
    // Sharp white-blue core (1-2 pixels)
    float core = smoothstep(0.006, 0.0, dist); //line thickness
    
    // Mid glow — bright blue, ~10 pixels radius
    float midGlow = smoothstep(0.03, 0.0, dist);
    midGlow = pow(midGlow, 2.0);
    
    // Wide halo — dimmer, ~30 pixels radius
    float halo = pow(smoothstep(0.20, 0.0, dist), 3.0);

    // Electric pink palette
    vec3 coreColor = vec3(1.0, 0.10, 0.65) * exp(-abs(uv.y - (hz + 0.002)) * 160.0) * (0.45 + bass * 1.0);
    vec3 midColor  = vec3(1.0, 0.15, 0.55);   // electric pink
    vec3 haloColor = vec3(0.6, 0.0, 0.4);     // deep pink/magenta

    // Combine: additive, weighted by intensity
    col += coreColor * core * 1.5;
    col += midColor  * midGlow * 1.2;
    col += haloColor * halo * 0.8;

    col += vec3(1.0, 0.20, 0.70) * exp(-abs(uv.y - (hz + 0.002)) * 160.0) * (0.45 + bass * 0.9);
    
    } else {
        // ---------- glossy floor in perspective ----------
        float d = hz - uv.y;
        float z = 1.0 / (d + 0.20);
        float x = (uv.x - 0.5) * asp * z * 1.3;
        vec2 wf = vec2(x, z * 2.0);

        col = mix(vec3(0.07, 0.0, 0.12), vec3(0.01, 0.0, 0.04), clamp(d * 1.8, 0.0, 1.0));

        vec2 q = wf - vec2(0.0, 6.0);
        col += spots(q, 0.9, t, treble) * smoothstep(5.5, 1.5, length(q)) * smoothstep(0.0, 0.08, d);

        // the neon strips reflected in the floor
        col += vec3(1.0, 0.10, 0.65) * exp(-d * 40.0) * (0.15 + bass * 0.35);
        col += vec3(0.0, 0.90, 1.00) * exp(-(d + 0.05) * 30.0) * 0.07;
    }

    // ---------- the mirror ball ----------
    vec2 bp = vec2((uv.x - 0.5) * asp, uv.y) - bc;
    float bd = length(bp);
    float br = 0.125 * (1.0 + bass * 0.05);
    col += vec3(1.0, 0.45, 0.9) * exp(-max(bd - br, 0.0) * 9.0) * (0.25 + bass * 0.7);
    if (bd < br) {
        vec2 bq = bp / br;
        float zz = sqrt(max(1.0 - dot(bq, bq), 0.0));
        vec3 bn = vec3(bq, zz);
        float spinA = t * 0.5;
        vec3 nr = vec3(bn.x * cos(spinA) + bn.z * sin(spinA), bn.y, -bn.x * sin(spinA) + bn.z * cos(spinA));
        vec2 tg = vec2(atan(nr.x, nr.z) * (10.0 / 3.14159265), asin(clamp(nr.y, -1.0, 1.0)) * (10.0 / 3.14159265) * 2.0);
        vec2 tid = floor(tg);
        vec2 tf = fract(tg);
        float th = hash21(tid);
        float shine = 0.20 + 0.80 * pow(max(0.0, sin(t * (2.0 + th * 4.0) + th * 40.0)), 6.0);
        vec3 tc = mix(vec3(0.55, 0.60, 0.80), neon(th * 1.2 + t * 0.05), 0.35 + treble * 0.45) * shine * (0.40 + 0.60 * zz);
        vec2 gf = smoothstep(0.0, 0.10, tf) * smoothstep(0.0, 0.10, 1.0 - tf);
        col = mix(col, tc * gf.x * gf.y * 1.4, smoothstep(br, br * 0.95, bd));
    }
    col += vec3(0.7) * smoothstep(0.006, 0.0, abs(bp.x)) * step(bc.y - 0.0, uv.y) * step(br, bp.y) * 0.4;   // chain

    col *= 1.0 - 0.25 * dot(uv - 0.5, uv - 0.5) * 4.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.30), 1.0);
}
