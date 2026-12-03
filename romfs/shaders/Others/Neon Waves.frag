// Neon Waves - stacked glowing ridge lines over a neon sun, retro "Unknown Pleasures" style
// Each ridge is drawn from the spectrum (mirrored, bass in the middle) with its own slow swell,
// and hides the ones behind it. Bass pulses the sun, treble sparkles the stars.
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
#define LAYERS 14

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

void main() {
    float asp = iResolution.x / iResolution.y;
    vec2 uv = vUV;
    float t = iTime;
    float bass = getBass();
    float treble = getTreble();

    // ---------- sky ----------
    vec3 col = mix(vec3(0.0, 0.0, 0.05), vec3(0.30, 0.0, 0.40), smoothstep(1.0, 0.45, uv.y));
    col = mix(col, vec3(1.0, 0.25, 0.45) * 0.65, smoothstep(0.62, 0.40, uv.y));

    vec2 sp = vec2(uv.x * 36.0 * asp * 0.5, uv.y * 24.0);
    float sr = hash21(floor(sp));
    col += vec3(0.8, 0.9, 1.0) * step(0.965, sr) * smoothstep(0.28, 0.0, length(fract(sp) - 0.5))
         * smoothstep(0.6, 0.9, uv.y) * (0.4 + 0.6 * sin(t * 2.0 + sr * 50.0)) * (0.6 + treble * 1.5);

    // neon sun, pulsing with the bass
    vec2 sc = vec2(0.5, 0.60);
    float sr0 = 0.20 * (1.0 + bass * 0.07);
    float sd = length(vec2((uv.x - sc.x) * asp, uv.y - sc.y));
    vec3 sun = mix(vec3(1.0, 0.08, 0.55), vec3(1.0, 0.72, 0.10), clamp((uv.y - sc.y) / sr0 * 0.5 + 0.5, 0.0, 1.0)) * 1.35;
    col += vec3(1.0, 0.25, 0.55) * exp(-max(sd - sr0, 0.0) * 6.0) * (0.30 + bass * 0.7);
    col = mix(col, sun, smoothstep(sr0, sr0 - 0.004, sd));

    // ---------- ridges, far to near ----------
    float xm = abs(uv.x * 2.0 - 1.0);                         // mirrored: bass in the middle
    float sx = 0.01 + 0.62 * xm * xm;
    // 3-tap average smooths the ridge a little (the spectrum is naturally jagged)
    float sv = clamp((lvl(sx - 0.012) + 2.0 * lvl(sx) + lvl(sx + 0.012)) * 0.25 * (1.0 + 0.7 * xm), 0.0, 1.3);
    float svp = pow(sv, 1.3);                                 // sharper peaks
    for (int l = 0; l < LAYERS; l++) {
        float fl = float(l);
        float lf = fl / float(LAYERS - 1);                    // 0 = far, 1 = near

        float base = 0.62 - 0.58 * pow(lf, 0.85);
        float amp = 0.03 + 0.20 * lf;

        float swell = 0.5 * sin(uv.x * (6.0 + fl * 0.7) + t * (0.45 + 0.05 * fl) + fl * 1.3)
                    + 0.25 * sin(uv.x * (17.0 + fl) - t * 0.8 + fl * 2.1);
        float crest = base + amp * (0.15 + 1.25 * svp * (0.65 + 0.35 * sin(fl * 1.7 + uv.x * 3.0)) + 0.35 * swell);

        // solid fill hides the ridges behind this one
        float below = smoothstep(crest, crest - 0.004, uv.y);
        vec3 tint = neon(0.90 - 0.42 * lf + 0.03 * sin(t * 0.2));
        vec3 fill = vec3(0.012, 0.0, 0.04) + tint * 0.05 * clamp((crest - uv.y) * 3.0, 0.0, 1.0);
        col = mix(col, fill, below);

        // glowing crest line
        float dy = abs(uv.y - crest);
        float line = exp(-dy * (380.0 - 200.0 * lf));
        float glow = exp(-dy * 24.0);
        col += tint * (line * (0.9 + 1.0 * sv + bass * 0.5) + glow * 0.10 * (0.5 + sv));
    }

    col *= 1.0 - 0.22 * dot(uv - 0.5, uv - 0.5) * 4.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.30), 1.0);
}
