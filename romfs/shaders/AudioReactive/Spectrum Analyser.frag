// Spectrum Analyser - LED block equaliser in fluorescent colours
// Each column is a stack of glowing blocks driven by the spectrum.
// The top block of every stack is a "jumper": it pops off the stack and falls back
// down under gravity (rises fast, lands slower). The louder the column, the bigger the jump.
// (Shaders have no memory between frames, so the jump is a timed arc rather than true peak-hold.)
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

#define COLS 20.0
#define ROWS 24.0

// ---- height tuning ----
#define GAIN 3.0       // overall sensitivity: raise if bars stay low, lower if they hit the top too often
#define CURVE 0.60     // below 1.0 lifts quiet sounds (smaller = more lift); 1.0 = linear
#define HEADROOM 0.95  // fraction of the screen the stacks can fill (the rest is room for the jumpers)

float spec(float x) {
    return texture2D(iChannel1, vec2(clamp(x, 0.0, 0.99), 0.0)).r;
}

float getBass() {
    float s = 0.0;
    for (int i = 0; i < 5; i++) s += spec(float(i) / 50.0);
    return s * 0.2;
}

float hash11(float n) { return fract(sin(n * 127.1) * 43758.5453); }

// pure, fully saturated hue wheel -> fluorescent colours
vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

// rounded box distance (negative inside)
float boxSDF(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - b + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

void main() {
    vec2 uv = vUV;
    float t = iTime;
    float bass = getBass();

    // ---------- background ----------
    vec3 col = mix(vec3(0.02, 0.0, 0.05), vec3(0.0, 0.01, 0.04), uv.y);
    col += neon(0.80 + t * 0.03) * 0.05 * (0.4 + bass) * (1.0 - uv.y);

    // panel coordinates (0..1 inside the block area)
    float px = (uv.x - 0.04) / 0.92;
    float py = (uv.y - 0.07) / 0.88;

    if (px >= 0.0 && px < 1.0 && py >= 0.0 && py < 1.0) {
        float cx = px * COLS;
        float c = floor(cx);
        float fx = fract(cx) - 0.5;
        float ry = py * ROWS;          // continuous row coordinate
        float r = floor(ry);
        float fy = ry - r - 0.5;

        // ----- this column's level (one spectrum fetch) -----
        float u = (c + 0.5) / COLS;
        float s = spec(0.01 + 0.68 * u * u);
        float L = clamp(s * (1.05 + 2.0 * u) * GAIN, 0.0, 1.0);
        L = pow(L, CURVE);

        float lit = floor(L * ROWS * HEADROOM + 0.5); // blocks in the stack (leaves head-room for jumps)

        vec2 bsz = vec2(0.46, 0.42);   // block half-size inside a cell
        float rad = 0.12;

        // hue climbs with height, shifts across the columns and drifts over time
        float hue = 0.36 + 0.60 * (r / ROWS) + 0.20 * u + t * 0.03;
        vec3 base = neon(hue);

        // ----- stack blocks -----
        float d = boxSDF(vec2(fx, fy), bsz, rad);
        float m = smoothstep(0.04, -0.02, d);
        float isLit = step(r + 0.5, lit);
        float shade = 0.85 + 0.30 * (fy + 0.5);       // slightly glossy: brighter toward the top of each block

        vec3 ghost = base * 0.07;                      // dim unlit LED
        vec3 on = base * shade * 1.25;
        col = mix(col, mix(ghost, on, isLit), m);
        col += base * isLit * exp(-max(d, 0.0) * 9.0) * 0.16 * (1.0 - m);   // soft halo around lit blocks

        // ----- the jumping top block -----
        float T = 1.1 + 0.7 * hash11(c * 3.7);
        float ph = fract(t / T + hash11(c * 9.1 + 4.0));
        float rise = 0.28;                               // fast up...
        float j = (ph < rise)
                ? 1.0 - (1.0 - ph / rise) * (1.0 - ph / rise)
                : 1.0 - pow((ph - rise) / (1.0 - rise), 2.0); // ...slower, accelerating fall

        float rest = lit + 0.5;                          // lands directly on the stack
        float room = max(ROWS - 0.5 - rest, 0.0);
        float amp = room * smoothstep(0.55, 0.95, L) * 0.95 + 1.5 * smoothstep(0.10, 0.50, L);
        float capC = rest + min(amp, room) * j;

        float vis = smoothstep(0.03, 0.08, L);
        float dc = boxSDF(vec2(fx, ry - capC), bsz, rad);
        float mc = smoothstep(0.04, -0.02, dc) * vis;
        vec3 capCol = mix(neon(0.36 + 0.60 * (capC / ROWS) + 0.20 * u + t * 0.03), vec3(1.0), 0.38) * 1.45;
        col = mix(col, capCol, mc);
        col += capCol * exp(-max(dc, 0.0) * 8.0) * 0.20 * vis * (1.0 - mc);
    }

    // glowing floor line
    float fl = exp(-abs(uv.y - 0.065) * 90.0);
    col += neon(0.55 + t * 0.05 + uv.x * 0.4) * fl * (0.35 + bass * 0.8);

    col *= 1.0 - 0.30 * dot(uv - 0.5, uv - 0.5) * 2.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.25), 1.0);
}
