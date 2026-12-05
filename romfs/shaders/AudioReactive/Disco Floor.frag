// Disco Floor - a glowing Saturday-Night-Fever dance floor
// Every tile listens to its own frequency (bass down the middle, treble at the sides) and a wave of colour
// rolls away from you. Two spotlights roam the floor, light fans sweep the back wall.
// Each tile gets its own disco color via a per-tile hash.
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
uniform sampler2D iChannel0; // Waveform
varying vec2 vUV;

// ============================================================================
// TUNING VARIABLES
// ============================================================================

// ---- audio ----
#define GAIN        2.5     // sensitivity: raise if it's too calm, lower if always maxed
#define CURVE       0.55    // below 1.0 lifts quiet sounds

// ---- scene layout ----
const float HORIZON      = 0.40;   // where the floor meets the wall (0 = bottom, 1 = top)
const float FLOOR_DEPTH  = 1.3;    // perspective strength (higher = deeper floor)
const float TILE_SIZE    = 0.55;   // floor tile size in world units (higher = bigger tiles)

// ---- tile colors ----
// BASE_HUE_LOW / BASE_HUE_HIGH define the color range tiles cycle through.
// 0.0 = red, 0.17 = yellow, 0.33 = green, 0.5 = cyan, 0.67 = blue, 0.83 = magenta, 1.0 = red
const float HUE_RANGE_LOW  = 0.0;    // 0.0 = full spectrum, 0.85 = mostly pink
const float HUE_RANGE_HIGH = 1.0;    // 1.0 = full spectrum, 0.95 = mostly pink
const float HUE_DRIFT      = 0.02;   // how fast tile colors cycle over time (0 = static, 0.1 = fast)
const float HUE_RANDOMNESS = 1.0;    // 1.0 = fully random per tile, 0.0 = uniform gradient

// ---- brightness ----
const float TILE_BRIGHTNESS    = 1.5;   // overall tile brightness
const float WAVE_STRENGTH      = 0.65;  // how strongly the rolling wave brightens tiles
const float BASS_FLASH         = 0.12;  // extra brightness on bass hits
const float CHECKER_CONTRAST   = 0.07;  // checkerboard brightness variation
const float SPOTLIGHT_STRENGTH = 0.55;  // roaming spotlight brightness

// ---- wall / atmosphere ----
const float HORIZON_LINE       = 0.25;  // brightness of the glowing horizon line
const float HORIZON_BASS_BOOST = 0.50;  // extra horizon glow on bass
const float FAN_TREBLE         = 0.80;  // wall light-fan response to treble
const float FAN_BASS           = 0.70;  // wall light-fan response to bass

// ============================================================================
// AUDIO HELPERS
// ============================================================================

float spec(float x) { return texture2D(iChannel1, vec2(clamp(x, 0.0, 0.99), 0.0)).r; }
float lvl(float x)  { return pow(clamp(spec(x) * GAIN, 0.0, 1.0), CURVE); }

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

// ============================================================================
// UTILITY HELPERS
// ============================================================================

float hash21(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }

vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

// ============================================================================
// MAIN
// ============================================================================

void main() {
    float asp = iResolution.x / iResolution.y;
    vec2 uv = vUV;
    float t = iTime;
    float bass = getBass();
    float treble = getTreble();

    vec3 col;
    
    // Smooth waveform: average 12 samples around each pixel
    float wave = 0.0;
    for (int i = 0; i < 12; i++) {
        float offset = (float(i) - 3.5) / 512.0;
        wave += texture2D(iChannel0, vec2(uv.x + offset, 0.2)).r;
    }
    wave /= 8.0;

    if (uv.y > HORIZON) {
        // ---------- back wall of the club ----------
        float h = (uv.y - HORIZON) / (1.0 - HORIZON);
        col = mix(vec3(0.12, 0.0, 0.18), vec3(0.0, 0.0, 0.04), smoothstep(0.0, 0.9, h));

        // light fans pouring from a mirror ball hidden above the screen
        vec2 d = vec2((uv.x - 0.5) * asp, uv.y - 1.06);
        float ang = atan(d.y, d.x);
        float dist = length(d);
        float fanA = pow(abs(sin(ang * 9.0 + t * 0.5)), 20.0);
        float fanB = pow(abs(sin(ang * 6.0 - t * 0.4)), 24.0);
        col += neon(0.88 + t * 0.03) * fanA * exp(-dist * 0.9) * (0.10 + treble * FAN_TREBLE);
        col += neon(0.50 + t * 0.03) * fanB * exp(-dist * 0.9 + sin(bass)) * (0.08 + bass * FAN_BASS);

        // glow rising off the lit floor
        col += neon(0.85 + 0.10 * sin(t * 0.3)) * exp(-(uv.y - HORIZON) * 9.0) * (0.35 + bass * 0.7);
    } else {
        // ---------- the floor, in perspective ----------
        float d = HORIZON - uv.y;
        float z = 1.0 / (d + 0.18);
        float x = (uv.x - 0.5) * asp * z * FLOOR_DEPTH;

        vec2 tp = vec2(x / TILE_SIZE, z * 2.0);
        vec2 id = floor(tp);
        vec2 f = fract(tp);

        // per-tile frequency response
        float u = clamp(abs(id.x + 0.5) / 7.0, 0.0, 1.0);
        float level = clamp(lvl(0.01 + 0.62 * u * u) * (1.0 + 0.8 * u), 0.0, 1.0);

        // rolling wave and checker
        float wave = 0.5 + 0.5 * sin(id.y * 0.55 - t * 2.2 + id.x * 0.2);
        float checker = mod(id.x + id.y, 2.0);

        // per-tile random hue (each tile gets its own disco color)
        float randHue = hash21(id) * HUE_RANDOMNESS;
        float tileHue = mix(randHue, 0.5, 1.0 - HUE_RANDOMNESS ) * (HUE_RANGE_HIGH - HUE_RANGE_LOW) + HUE_RANGE_LOW + wave;
        tileHue += t * HUE_DRIFT;
        vec3 tc = neon(tileHue);

        // brightness
        float bright = 0.10 + CHECKER_CONTRAST * checker
                     + level * TILE_BRIGHTNESS * (1.0 - WAVE_STRENGTH + WAVE_STRENGTH * wave)
                     + bass * BASS_FLASH;

        // two roaming spotlights brighten the tiles under them
        vec2 w = vec2(x, z * 2.0 * TILE_SIZE);
        vec2 s1 = vec2(sin(t * 0.5) * 2.4, 4.6 + cos(t * 0.4) * 1.2);
        vec2 s2 = vec2(cos(t * 0.37 + 1.0) * 2.8, 4.6 + sin(t * 0.55) * 1.3);
        float spot = exp(-dot(w - s1, w - s1) * 0.9) + exp(-dot(w - s2, w - s2) * 0.9);
        bright += spot * SPOTLIGHT_STRENGTH;

        // tile with glossy bevel and dark grout
        vec2 e = min(f, 1.0 - f);
        float edge = min(e.x, e.y);
        float tile = smoothstep(0.03, 0.07, edge);
        tile = mix(0.6, tile, smoothstep(0.0, 0.08, d));
        col = tc * bright * (0.70 + 0.55 * smoothstep(0.0, 0.40, edge)) * tile;
        col += vec3(1.0) * spot * 0.12 * tile;

        // haze towards the horizon
        col = mix(col, vec3(0.50, 0.06, 0.65) * (0.30 + bass * 0.45), exp(-d * 13.0) * 0.6);
    }

    // horizon line
    col += vec3(1.0, 0.3, 0.8) * exp(-abs(uv.y - HORIZON) * 90.0)
         * (HORIZON_LINE + bass * HORIZON_BASS_BOOST);

    // vignette
    col *= 1.0 - 0.25 * dot(uv - 0.5, uv - 0.5) * 4.0 + sin(bass/2.0);

    gl_FragColor = vec4(col / (1.0 + col * 0.30), 1.0);
}