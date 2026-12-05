// 3-Layer Parallax Snowfall - black-keyed JPEG middle layer with background & foreground snow
precision mediump float;
//!scroller off
//!audio off
//!iChannel2 "snowmen.jpg"

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel0;
uniform sampler2D iChannel1;
uniform sampler2D iChannel2;
varying vec2 vUV;

// ---- tuning ----
#define SNOW_DENSITY        35.0
#define BG_DENSITY_MULT     1.6    // background snow: more flakes (reads as "far away")
#define FG_DENSITY_MULT     0.6    // foreground snow: fewer flakes (doesn't obscure the image)
#define SNOW_SPEED_MIN      0.10
#define SNOW_SPEED_MAX      0.20
#define SNOW_SIZE_MIN       0.008
#define SNOW_SIZE_MAX       0.018
#define SNOW_SWAY           0.04
#define SNOW_SWAY_FREQ      0.6
#define SNOW_SPIN_MIN       0.2
#define SNOW_SPIN_MAX       1.2
#define SNOW_BRIGHTNESS     1.4
#define SNOW_ARM_SHARPNESS  3.0

// Parallax depth tuning
// BG_DEPTH_SCALE and FG_DEPTH_SCALE now drive BOTH flake size and fall speed.
// Lower = smaller/slower (far away), higher = larger/faster (close to camera).
#define BG_DEPTH_SCALE      0.55   // background flakes: small & slow
#define FG_DEPTH_SCALE      1.10   // foreground flakes: large & fast
#define FG_BRIGHTNESS       1.15

// Middle image horizontal parallax drift tuning
#define IMG_DRIFT_AMP       0.0
#define IMG_DRIFT_SPEED     0.0
#define BG_DRIFT_FACTOR     0.0

// Color-key (transparent color) tuning for JPEG
#define KEY_COLOR           vec3(0.0, 0.0, 0.0)
#define KEY_THRESHOLD       0.04
#define KEY_FEATHER         0.12

// Foreground / background fade-out positions
#define FG_FADE_START  -0.55
#define FG_FADE_END    -0.85
#define BG_FADE_START  -0.75
#define BG_FADE_END    -0.95

float hash21(vec2 p) {
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

mat2 rot(float a) {
    float c = cos(a), s = sin(a);
    return mat2(c, -s, s, c);
}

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

            // Fall speed: scales with depthMult only (not layerScale) so foreground
            // isn't absurdly fast. BG falls ~0.55x, FG falls ~1.10x.
            float fallMult = depthMult * 1.4;
            float flakeY = baseY - t * fallSpeed * fallMult;
            flakeY = mod(flakeY + 1.15, 2.3) - 1.15;

            float swayPhase = h * 6.28;
            float swayAmp = SNOW_SWAY * (0.5 + fract(h * 5.7));
            float sway = sin(t * SNOW_SWAY_FREQ + swayPhase) * swayAmp
                       + sin(t * SNOW_SWAY_FREQ * 1.7 + swayPhase * 1.3) * swayAmp * 0.4;

            flakeX += sway;

            // FIXED: flake size now scales WITH depthMult (BG smaller, FG larger),
            // not divided by layerScale.
            float flakeSize = mix(SNOW_SIZE_MIN, SNOW_SIZE_MAX, fract(h * 7.3)) * depthMult;

            float spinSpeed = mix(SNOW_SPIN_MIN, SNOW_SPIN_MAX, fract(h * 3.1)) * (h > 0.5 ? 1.0 : -1.0);
            float flakeAngle = t * spinSpeed + h * 6.28;

            vec2 flakePos = vec2(flakeX, flakeY);
            vec2 flake = snowflake(p, flakePos, flakeSize, flakeAngle, h);

            // Fade in at top, fade out at bottom
            float topFade = smoothstep(1.15, 1.0, flakeY);
            float bottomFade;

            if (brightMult > 1.0) {
                // Foreground: fade out earlier (on-screen)
                bottomFade = 1.0 - smoothstep(FG_FADE_START, FG_FADE_END, flakeY);
            } else {
                // Background: fade out later (closer to bottom edge)
                bottomFade = 1.0 - smoothstep(BG_FADE_START, BG_FADE_END, flakeY);
            }

            float edgeFade = topFade * bottomFade;
            float b = SNOW_BRIGHTNESS * brightMult * edgeFade;
            snow += vec3(flake.x * b) + vec3(flake.y * b * 0.3);
        }
    }

    return snow;
}

/*
Fade position reference (FG_FADE_START, FG_FADE_END):
-0.4, -0.7   Fades high up (near mid-screen)
-0.55, -0.85 Fades near bottom (default)
-0.75, -0.95 Fades very close to the bottom edge
-0.6, -0.7   Sharp fade (only 10% of screen height)
-0.3, -0.9   Gradual fade (60% of screen height)
*/

void main() {
    float t = iTime;
    float asp = iResolution.x / iResolution.y;

    // Gentle back-and-forth drift for the middle layer
    float imgOffsetU = sin(t * IMG_DRIFT_SPEED) * IMG_DRIFT_AMP;
    vec2 imgUV = clamp(vUV - vec2(imgOffsetU, 0.0), 0.0, 1.0);
    vec3 imgRGB = texture2D(iChannel2, imgUV).rgb;

    // Key out pixels close to KEY_COLOR (black) so background snow shows through
    float colorDist = length(imgRGB - KEY_COLOR);
    float keyMask = smoothstep(KEY_THRESHOLD, KEY_THRESHOLD + KEY_FEATHER, colorDist);

    // Prevent edge clipping if the image reaches the left/right border during drift
    float edgeMaskX = step(0.001, vUV.x - imgOffsetU) * step(vUV.x - imgOffsetU, 0.999);
    float imgAlpha = keyMask * edgeMaskX;

    // Screen coordinates for background snow
    vec2 pBg = (vUV - 0.5) * 2.0;
    pBg.x = (pBg.x - imgOffsetU * 2.0 * BG_DRIFT_FACTOR) * asp;

    // Screen coordinates for foreground snow
    vec2 pFg = (vUV - 0.5) * 2.0;
    pFg.x *= asp;

    // Layer 1: Background snow
    vec3 bgSnow = renderSnowBand(pBg, t, 0, 1, BG_DEPTH_SCALE, 0.85, BG_DENSITY_MULT);

    // Layer 2: Middle image over background snow
    vec3 middleLayer = mix(bgSnow, imgRGB, imgAlpha);

    // Layer 3: Foreground snow over everything
    vec3 fgSnow = renderSnowBand(pFg, t, 2, 2, FG_DEPTH_SCALE, FG_BRIGHTNESS, FG_DENSITY_MULT);

    vec3 finalColor = middleLayer + fgSnow;
    gl_FragColor = vec4(finalColor, 1.0);
}