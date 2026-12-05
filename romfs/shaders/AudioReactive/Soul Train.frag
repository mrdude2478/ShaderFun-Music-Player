// Soul Train - fourteen rows of marquee bulbs, chasing, pulsing and rippling
// Every few seconds the light show changes pattern: chase, alternating pulse, then a ripple from the centre.
// Each row follows its own slice of the spectrum (bass at the bottom, treble at the top).
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

// ---- audio tuning ----
#define GAIN 4.0
#define CURVE 0.0
#define COLS 80.0
#define ROWS 20.0

float spec(float x) { return texture2D(iChannel1, vec2(clamp(x, 0.0, 0.99), 0.0)).r; }
float lvl(float x) { return pow(clamp(spec(x) * GAIN, 0.0, 1.0), CURVE); }

float getBass() {
    float s = 0.0;
    for (int i = 0; i < 5; i++) s += spec(float(i) / 50.0);
    return pow(clamp(s * 0.2 * GAIN, 0.0, 1.0), CURVE);
}

vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

void main() {
    float asp = iResolution.x / iResolution.y;
    vec2 uv = vUV;
    float t = iTime;
    float bass = getBass();

    // the bulb field fills the middle of the screen; bulbs are round on any aspect ratio
    float cellH = 0.86 / ROWS;
    float cellW = cellH / asp;
    float cols = floor(1.0 / cellW);
    vec2 g = vec2(uv.x / cellW, (uv.y - 0.07) / cellH);
    vec2 id = floor(g);
    vec2 f = fract(g) - 0.5;
    float inField = step(0.0, g.y) * step(g.y, ROWS);

    float row = clamp(id.y, 0.0, ROWS - 1.0);
    float rowN = row / (ROWS - 1.0);
    float level = clamp(lvl(0.01 + 0.62 * (1.0 - rowN) * (1.0 - rowN)) * (1.0 + 0.9 * rowN), 0.0, 1.2);   // bass low, treble high

    float mode = mod(floor(t / 6.0), 3.0);
    float tm = fract(t / 6.0);
    float dirn = mod(row, 2.0) * 2.0 - 1.0;
    float cn = id.x / cols;

    float b;
    if (mode < 0.5) {
        // chase: a bright head with a fading tail runs along every row, alternate rows go opposite ways
        float ph = fract(cn * 2.0 - t * 0.45 * dirn + row * 0.07);
        b = exp(-ph * 4.0);
    } else if (mode < 1.5) {
        // alternating rows pulse
        b = 0.5 + 0.5 * sin(t * 4.5 + row * 0.9 + mod(id.x, 2.0) * 3.14159);
        b = b * b;
    } else {
        // ripple spreading from the middle
        float dd = length(vec2(id.x - cols * 0.5, (row - (ROWS - 1.0) * 0.5) * 1.0));
        b = 0.5 + 0.5 * sin(dd * 0.8 - t * 4.0);
        b = b * b;
    }

    vec3 c = neon(0.92 - rowN * 0.62 + 0.03 * sin(t * 0.3));          // pink at the bottom up through the rainbow
    float bright = 0.10 + b * (0.35 + 1.5 * level);

    // the bulb itself: hot centre, soft glow
    float d = length(f);
    float bulb = smoothstep(0.44, 0.30, d);
    float glow = exp(-d * 5.0) * 0.60 * smoothstep(0.50, 0.28, d);   // fades out before the cell edge, so no boxy outline
    vec3 col = vec3(0.02, 0.0, 0.05);
    col += c * (bulb * 0.9 + glow) * bright * inField;
    col += vec3(1.0, 0.95, 0.9) * smoothstep(0.20, 0.0, d) * bright * 0.8 * inField;

    // a dim tube behind each row
    col += c * exp(-abs(f.y) * 9.0) * 0.045 * inField;

    // flash when the pattern changes
    col += vec3(1.0, 0.9, 1.0) * exp(-tm * 16.0) * 0.25 * inField;

    col *= 1.0 - 0.22 * dot(uv - 0.5, uv - 0.5) * 4.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.30), 1.0);
}
