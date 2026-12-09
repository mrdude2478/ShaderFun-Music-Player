// Santa Aurora - Northern Lights sky, black-keyed image, snow front and back
precision mediump float;
//!scroller off
//!audio off
//!iChannel2 "xmas.jpg"

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel0;
uniform sampler2D iChannel1;
uniform sampler2D iChannel2;
varying vec2 vUV;

// ============================================================================
// AURORA TUNING (background sky)
// ============================================================================
#define AURORA_BANDS        5.0
#define AURORA_SPEED        0.08
#define AURORA_WAVE         0.6
#define AURORA_WAVE_FREQ    0.5
#define AURORA_GREEN        vec3(0.15, 1.0, 0.45)
#define AURORA_MAGENTA      vec3(0.9, 0.2, 0.85)
#define AURORA_BLUE         vec3(0.2, 0.4, 1.0)
#define AURORA_BRIGHTNESS   0.255

// Aurora vertical fade (0 = bottom of screen, 1 = top)
#define AURORA_FADE_START   0.75
#define AURORA_FADE_END     0.45

// Stars
#define STAR_DENSITY        0.904

// ============================================================================
// BACKGROUND SNOW (between aurora and image)
// ============================================================================
#define BG_DENSITY_MULT     1.6
#define BG_DEPTH_SCALE      0.55
#define BG_BRIGHTNESS       0.85
#define BG_FADE_START       -0.75
#define BG_FADE_END         -0.95

// ============================================================================
// FOREGROUND SNOW (in front of everything)
// ============================================================================
#define SNOW_DENSITY        35.0
#define FG_DENSITY_MULT     0.6
#define SNOW_SPEED_MIN      0.10
#define SNOW_SPEED_MAX      0.20
#define SNOW_SIZE_MIN       0.008
#define SNOW_SIZE_MAX       0.018
#define SNOW_SWAY           0.06
#define SNOW_SWAY_FREQ      0.4
#define SNOW_SPIN_MIN       0.2
#define SNOW_SPIN_MAX       1.2
#define SNOW_BRIGHTNESS     1.0
#define SNOW_ARM_SHARPNESS  3.0
#define FG_DEPTH_SCALE      1.10
#define FG_BRIGHTNESS       1.15
#define FG_FADE_START       -0.55
#define FG_FADE_END         -0.85

// ============================================================================
// IMAGE KEYING
// ============================================================================
#define KEY_COLOR           vec3(0.055, 0.059, 0.059)
#define KEY_THRESHOLD       0.0
#define KEY_FEATHER         0.12

// ============================================================================
// HELPERS
// ============================================================================
float hash21(vec2 p) {
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

mat2 rot(float a) {
    float c = cos(a), s = sin(a);
    return mat2(c, -s, s, c);
}

float noise2(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float fbm(vec2 p) {
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 4; i++) {
        v += a * noise2(p);
        p *= 2.1;
        a *= 0.5;
    }
    return v;
}

// ============================================================================
// AURORA
// ============================================================================
vec3 aurora(vec2 uv, float t) {
    vec3 col = vec3(0.0);

    float x = (uv.x - 0.5) * 1.4;
    float y = uv.y;

    // Sky gradient
    vec3 sky = mix(vec3(0.01, 0.01, 0.05), vec3(0.0, 0.0, 0.02), smoothstep(0.3, 1.0, y));
    col += sky;

    // Stars
    vec2 starP = uv * 200.0;
    vec2 starId = floor(starP);
    float starHash = hash21(starId);
    if (starHash > STAR_DENSITY) {
        vec2 starLocal = fract(starP) - 0.5;
        float starDot = smoothstep(0.3, 0.0, length(starLocal));
        float twinkle = 0.5 + 0.5 * sin(t * 2.0 + starHash * 50.0);
        col += vec3(1.0, 0.95, 0.9) * starDot * twinkle * 0.6;
    }

    // Aurora curtains
    for (int band = 0; band < 5; band++) {
        float fb = float(band);
        if (fb >= AURORA_BANDS) continue;

        float bandPhase = fb * 1.7;
        float bandSpeed = AURORA_SPEED * (0.7 + fb * 0.15);
        float bandWave = AURORA_WAVE * (0.6 + fb * 0.1);
        float bandFreq = AURORA_WAVE_FREQ * (0.8 + fb * 0.15);

        float wave = sin(y * bandFreq + t * bandSpeed * 3.0 + bandPhase) * bandWave;
        wave += sin(y * bandFreq * 1.7 - t * bandSpeed * 2.0 + bandPhase * 2.0) * bandWave * 0.5;

        float curtainX = fb * 0.18 - 0.35 + wave;
        float d = abs(x - curtainX);

        float vEnv = smoothstep(0.25, 0.42, y) * (1.0 - smoothstep(AURORA_FADE_START, AURORA_FADE_END, y));

        float hEnv = exp(-d * d * 12.0);
        float n = fbm(vec2(x * 3.0 + t * 0.05 + fb, y * 2.0 - t * 0.1));
        float flicker = 0.7 + 0.3 * n;

        vec3 c;
        float colorMix = fract(fb * 0.4 + t * 0.02);
        if (fb < 1.5) {
            c = AURORA_GREEN;
        } else if (fb < 3.0) {
            c = mix(AURORA_GREEN, AURORA_MAGENTA, colorMix);
        } else {
            c = mix(AURORA_MAGENTA, AURORA_BLUE, colorMix);
        }

        float intensity = hEnv * vEnv * flicker * AURORA_BRIGHTNESS;
        col += c * intensity;
    }

    // Soft glow at the bottom of the sky
    col += vec3(0.1, 0.2, 0.15) * smoothstep(0.4, 0.0, y) * 0.4;

    return col;
}

// ============================================================================
// SNOW
// ============================================================================
vec2 snowflake(vec2 uv, vec2 pos, float size, float angle, float h) {
    vec2 d = rot(angle) * (uv - pos);
    float r = length(d);
    float a = atan(d.y, d.x);

    float arm = abs(sin(a * 3.0));
    arm = pow(arm, SNOW_ARM_SHARPNESS);

    float branch = 0.5 + 0.5 * sin(r / size * 18.0 + h * 20.0);
    branch = pow(branch, 4.0) * 0.6;

    float radial = 1.0 - smoothstep(size * 0.15, size, r);
    float crystal = arm * radial * (1.0 + branch * 0.8);
    float core = smoothstep(size * 0.4, 0.0, r) * 0.7;

    return vec2(crystal, core);
}

vec3 renderSnowBand(vec2 p, float t, int startLayer, int endLayer, float depthMult, float brightMult, float densityMult) {
    vec3 snow = vec3(0.0);

    for (int i = 0; i < 3; i++) {
        if (i < startLayer || i > endLayer) continue;

        float fi = float(i);
        float layerScale = (1.0 + fi * 0.6) * depthMult;
        float layerDensity = SNOW_DENSITY * densityMult * (1.0 + fi * 0.3);

        float cellW = 2.0 / layerDensity;
        float baseCellX = floor(p.x * layerScale / cellW);

        for (int c = -4; c <= 4; c++) {
            float cellX = baseCellX + float(c);

            float h = hash21(vec2(cellX, fi * 31.7));
            if (h < 0.4) continue;

            float flakeX = (cellX + 0.5) * cellW / layerScale
                         + (hash21(vec2(cellX, fi * 7.3)) - 0.5) * cellW * 0.8 / layerScale;

            float baseY = fract(h * 17.3) * 2.3 - 1.15;
            float fallSpeed = SNOW_SPEED_MIN + fract(h * 11.3) * (SNOW_SPEED_MAX - SNOW_SPEED_MIN);

            float fallMult = depthMult * 1.4;
            float flakeY = baseY - t * fallSpeed * fallMult;
            flakeY = mod(flakeY + 1.15, 2.3) - 1.15;

            float swayPhase = h * 6.28;
            float swayAmp = SNOW_SWAY * (0.5 + fract(h * 5.7));
            float sway = sin(t * SNOW_SWAY_FREQ + swayPhase) * swayAmp
                       + sin(t * SNOW_SWAY_FREQ * 1.7 + swayPhase * 1.3) * swayAmp * 0.4;

            flakeX += sway;

            float flakeSize = mix(SNOW_SIZE_MIN, SNOW_SIZE_MAX, fract(h * 7.3)) * depthMult;
            float spinSpeed = mix(SNOW_SPIN_MIN, SNOW_SPIN_MAX, fract(h * 3.1)) * (h > 0.5 ? 1.0 : -1.0);
            float flakeAngle = t * spinSpeed + h * 6.28;

            vec2 flakePos = vec2(flakeX, flakeY);
            vec2 flake = snowflake(p, flakePos, flakeSize, flakeAngle, h);

            float topFade = smoothstep(1.15, 1.0, flakeY);
            float bottomFade;

            if (brightMult > 1.0) {
                bottomFade = 1.0 - smoothstep(FG_FADE_START, FG_FADE_END, flakeY);
            } else {
                bottomFade = 1.0 - smoothstep(BG_FADE_START, BG_FADE_END, flakeY);
            }

            float edgeFade = topFade * bottomFade;
            float b = SNOW_BRIGHTNESS * brightMult * edgeFade;
            snow += vec3(flake.x * b) + vec3(flake.y * b * 0.3);
        }
    }

    return snow;
}

// ============================================================================
// MAIN
// ============================================================================
void main() {
    float t = iTime;
    float asp = iResolution.x / iResolution.y;

    // --- Layer 1: Aurora sky (backmost) ---
    vec3 bgSky = aurora(vUV, t);

    // --- Layer 1.5: Background snow in front of the aurora ---
    vec2 pBg = (vUV - 0.5) * 2.0;
    pBg.x *= asp;
    vec3 bgSnow = renderSnowBand(pBg, t, 0, 1, BG_DEPTH_SCALE, BG_BRIGHTNESS, BG_DENSITY_MULT);
    bgSky += bgSnow;

    // --- Layer 2: Image (middle) over the aurora + background snow ---
    vec3 imgRGB = texture2D(iChannel2, vUV).rgb;
    float colorDist = length(imgRGB - KEY_COLOR);
    float keyMask = smoothstep(KEY_THRESHOLD, KEY_THRESHOLD + KEY_FEATHER, colorDist);
    vec3 middleLayer = mix(bgSky, imgRGB, keyMask);

    // --- Layer 3: Foreground snow over everything ---
    vec2 pFg = (vUV - 0.5) * 2.0;
    pFg.x *= asp;
    vec3 fgSnow = renderSnowBand(pFg, t, 2, 2, FG_DEPTH_SCALE, FG_BRIGHTNESS, FG_DENSITY_MULT);

    vec3 finalColor = middleLayer + fgSnow;
    gl_FragColor = vec4(finalColor, 1.0);
}