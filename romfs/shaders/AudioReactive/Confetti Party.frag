// Confetti Party - paper confetti fluttering down in three depth layers
// Every piece flips and spins as it falls and glows with its own frequency,
// so the whole room twinkles with the music. Bass pulses the party glow behind.
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

// ---- audio tuning ----
#define GAIN 2.0
#define CURVE 0.75
#define TAU 6.28318530718

float spec(float x) { return texture2D(iChannel1, vec2(clamp(x, 0.0, 0.99), 0.0)).r; }
float lvl(float x) { return pow(clamp(spec(x) * GAIN, 0.0, 1.0), CURVE); }

float getBass() {
    float s = 0.0;
    for (int i = 0; i < 5; i++) s += spec(float(i) / 50.0);
    return pow(clamp(s * 0.2 * GAIN, 0.0, 1.0), CURVE);
}

vec2 hash22(vec2 p) {
    p = vec2(dot(p, vec2(127.1, 311.7)), dot(p, vec2(269.5, 183.3)));
    return fract(sin(p) * 43758.5453);
}

vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

void main() {
    float asp = iResolution.x / iResolution.y;
    vec2 p = (vUV - 0.5) * 2.0;
    p.x *= asp;
    float t = iTime;
    float bass = getBass();

    // party backdrop: dark violet with two big coloured light pools that pulse on the bass
    vec3 col = mix(vec3(0.05, 0.0, 0.11), vec3(0.0, 0.02, 0.07), vUV.y);
    col += neon(0.88 + 0.06 * sin(t * 0.2)) * exp(-length(p - vec2(-0.9 * asp * 0.6, -0.5)) * 1.6) * (0.15 + bass * 0.45);
    col += neon(0.52 + 0.06 * sin(t * 0.25)) * exp(-length(p - vec2(0.9 * asp * 0.6, 0.6)) * 1.6) * (0.12 + bass * 0.40);

    for (int l = 0; l < 3; l++) {
        float fl = float(l);
        float scale = 2.3 + 1.5 * fl;                                  // far layers: smaller, more numerous
        vec2 q = p * scale;
        q.y += t * (1.0 + 0.8 * fl);                                   // falling
        q.x += sin(t * 0.7 + fl * 2.0 + q.y * 0.3) * 0.35;              // swaying

        vec2 id = floor(q);
        vec2 f = fract(q) - 0.5;
        vec2 h = hash22(id + fl * 17.7);
        vec2 h2 = hash22(id * 1.3 + 9.4);

        float present = step(0.38, h.x);
        vec2 c = (h - 0.5) * 0.30;

        // the paper flips as it falls: its apparent width follows |cos(flip)|, and it spins in the plane too
        float flip = t * (1.5 + 3.0 * h2.x) + h2.y * 30.0;
        float wv = abs(cos(flip)) * 0.85 + 0.06;
        float rz = h.y * TAU + t * (0.6 * (h2.y - 0.5));
        vec2 lp = mat2(cos(rz), -sin(rz), sin(rz), cos(rz)) * (f - c);
        float d = max(abs(lp.x) / (0.26 * wv), abs(lp.y) / 0.13);
        float piece = smoothstep(1.0, 0.82, d);

        float shade = 0.55 + 0.45 * cos(flip);                          // flat paper catches the light as it turns
        float level = lvl(0.01 + 0.62 * h.y * h.y) * (1.0 + 1.0 * h.y);
        float bright = 0.55 + 1.4 * clamp(level, 0.0, 1.0);

        vec3 pc = neon(h2.x * 1.3 + h.x * 0.7);
        col += pc * piece * shade * bright * present * (0.95 - 0.15 * fl);
        col += vec3(1.0) * piece * pow(max(0.0, cos(flip)), 20.0) * 0.35 * present;   // glint when it faces the light
    }

    col *= 1.0 - 0.22 * dot(vUV - 0.5, vUV - 0.5) * 4.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.30), 1.0);
}
