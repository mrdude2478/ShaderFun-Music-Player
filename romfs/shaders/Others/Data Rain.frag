// Data Rain - digital rain in fluorescent colours
// Each column listens to its own frequency: loud columns grow long, bright trails.
// Bass brightens the whole screen and flashes the white leading characters.
precision highp float;
//!scroller off
//!audio off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

// ---- audio tuning ----
#define GAIN 2.0
#define CURVE 0.75
#define COLS 48.0

float spec(float x) { return texture2D(iChannel1, vec2(clamp(x, 0.0, 0.99), 0.0)).r; }
float lvl(float x) { return pow(clamp(spec(x) * GAIN, 0.0, 1.0), CURVE); }

float getBass() {
    float s = 0.0;
    for (int i = 0; i < 5; i++) s += spec(float(i) / 50.0);
    return pow(clamp(s * 0.2 * GAIN, 0.0, 1.0), CURVE);
}

float hash11(float n) { return fract(sin(n * 127.1) * 43758.5453); }
float hash21(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }

vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

void main() {
    float asp = iResolution.x / iResolution.y;
    float t = iTime;
    float bass = getBass();

    float rows = COLS / asp;                                   // square cells
    vec2 g = vec2(vUV.x * COLS, (1.0 - vUV.y) * rows);         // grid coordinates, y grows downward
    float cx = floor(g.x);
    float ry = g.y;
    float rowi = floor(ry);
    vec2 f = fract(g);

    float u = (cx + 0.5) / COLS;
    float level = clamp(lvl(0.01 + 0.68 * u * u) * (1.0 + 1.8 * u), 0.0, 1.0);

    vec3 col = vec3(0.0, 0.004, 0.02);
    col += neon(0.55 + u * 0.3) * 0.012;

    for (int k = 0; k < 2; k++) {
        float fk = float(k);
        float sd = cx * 7.13 + fk * 91.7;
        float speed = 3.5 + 7.0 * hash11(sd);                   // rows per second
        float len = 6.0 + 20.0 * level + 4.0 * hash11(sd + 1.0);
        float cycle = rows + len + 4.0;
        float head = mod(t * speed + hash11(sd + 2.0) * cycle, cycle) - 2.0;
        float dd = head - ry;                                   // rows behind the head

        float inTrail = step(0.0, dd) * step(dd, len);
        float fade = (1.0 - dd / len);
        fade *= fade;

        // little pixel glyphs that re-roll as they fall
        float tick = floor(t * (3.0 + 4.0 * hash11(sd + 3.0)) + hash11(cx + rowi * 0.37) * 10.0);
        vec2 gf = (f - 0.14) / 0.72;
        float inside = step(0.0, gf.x) * step(gf.x, 1.0) * step(0.0, gf.y) * step(gf.y, 1.0);
        vec2 pg = gf * vec2(4.0, 6.0);
        float bit = step(0.46, hash21(floor(pg) + vec2(rowi * 1.3 + cx * 7.0, tick + fk * 17.0)));
        vec2 pf = fract(pg) - 0.5;
        float pix = smoothstep(0.5, 0.32, max(abs(pf.x), abs(pf.y)));
        float glyph = bit * pix * inside;

        float isHead = step(0.0, dd) * smoothstep(1.4, 0.0, dd);
        vec3 trailCol = neon(0.50 + 0.36 * u + 0.05 * fk + 0.04 * sin(t * 0.15 + u * 3.0));
        vec3 c = mix(trailCol, vec3(0.92, 1.0, 1.0), isHead * (0.6 + bass * 0.4));

        float strength = 0.75 + level * 1.6;
        col += c * glyph * inTrail * fade * strength;
        col += trailCol * inTrail * fade * 0.07 * (0.5 + level);                    // soft underglow
        col += c * isHead * (0.15 + level * 0.3) * exp(-length(f - 0.5) * 3.0);    // glow around the head
    }

    col *= 0.80 + bass * 0.55;
    col *= 1.0 - 0.25 * dot(vUV - 0.5, vUV - 0.5) * 4.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.30), 1.0);
}
