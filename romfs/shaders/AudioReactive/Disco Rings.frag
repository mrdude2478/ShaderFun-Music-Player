// Strobe Wall - a wall of LED panels cycling through four light shows
// Every five seconds the wall flashes and switches pattern: equaliser, ripple, diagonal sweep, checker flip.
// Columns follow the spectrum (bass in the middle), the ripple and flip patterns follow the bass.
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
uniform sampler2D iChannel0; // Waveform
varying vec2 vUV;

// ---- audio tuning ----
#define GAIN 6.0
#define CURVE 0.75
#define COLS 58.0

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
    
    // Smooth waveform: average 12 samples around each pixel
    float wave = 0.0;
    for (int i = 0; i < 12; i++) {
        float offset = (float(i) - 3.5) / 512.0;
        wave += texture2D(iChannel0, vec2(uv.x + offset, 0.2)).r;
    }
    wave /= 8.0;

    float rows = COLS / asp;                                // square panels
    vec2 g = vec2(uv.x * COLS, uv.y * rows);
    vec2 id = floor(g);
    vec2 f = fract(g) - 0.5;

    float u = (id.x + 0.5) / COLS;
    float um = abs(u * 2.0 - 1.0);
    float level = clamp(lvl(0.01 + 0.62 * um * um) * (1.0 + 0.9 * um), 0.0, 1.0);

    float mode = mod(floor(t / 5.0), 4.0); //change 4.0 if we add extra modes..
    float tm = fract(t / 5.0);
    float ry = (id.y + 0.5) / rows;

    float I = 0.0;
    float hue = 0.5;
    if (mode < 0.5) {
        // equaliser: columns rise with their frequency, hot at the top
        float dd = length(vec2(id.x + 0.5 - COLS * 0.5, id.y + 0.5 - rows * 0.5));
        I = pow(0.5 + 0.5 * sin(dd * 2.0 - t * 6.0), 2.0) * (0.5 + 0.5 * bass);
        hue = 0.10 + dd * 0.012 + cos(bass);
    } else if (mode < 1.5) {
        // ripples from the middle
        float dd = length(vec2(id.x + 0.5 - COLS * 0.5, id.y + 0.5 - rows * 0.5));
        I = pow(0.5 + 0.5 * sin(dd * 1.1 - t * 5.0), 2.0) * (0.35 + 0.65 * bass);
        hue = 0.88 + dd * 0.02;
    } else if (mode < 2.5) {
        // central pulse
        float dd = length(vec2(id.x + 0.5 - COLS * 0.5, id.y + 0.5 - rows * 0.5));
        I = pow(0.5 + 0.5 * sin(dd * 2.0 - t * 6.0), 2.0) * (0.5 + 0.5 * bass);
        hue = 0.60 + dd * 0.06 + cos(wave);
    } else {
        // central pulse
        float dd = length(vec2(id.x + 0.5 - COLS * 0.5, id.y + 0.5 - rows * 0.5));
        I = pow(0.5 + 0.5 * sin(dd * 2.0 - t * 6.0), 2.0) * (0.5 + 0.5 * bass);
        hue = 0.30 + dd * 0.03 + cos(wave);
    }
    vec3 c = neon(hue);

    // a rounded square LED panel with a glossy top edge
    float d = max(abs(f.x), abs(f.y));
    float panel = smoothstep(0.46, 0.40, d);
    float bevel = 0.72 + 0.28 * (f.y + 0.5);
    vec3 col = vec3(0.015, 0.0, 0.035);
    col += c * (0.035 + I * 1.35) * panel * bevel;
    col += vec3(1.0) * smoothstep(0.38, 0.0, length(f)) * I * 0.22 * panel;
    col += c * exp(-max(d - 0.40, 0.0) * 14.0) * I * 0.28;           // light spilling out of lit panels

    // flash when the pattern changes
    col += vec3(1.0, 0.95, 1.0) * exp(-tm * 14.0) * 0.45 * panel;

    col *= 1.0 - 0.22 * dot(uv - 0.5, uv - 0.5) * 4.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.30), 1.0);
}
