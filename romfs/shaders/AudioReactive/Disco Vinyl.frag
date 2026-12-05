// Disco Vinyl - a spinning record under the disco lights
// Twelve tracks of grooves each follow their own frequency (bass near the label, treble near the edge),
// a rainbow sheen glides across the vinyl, and a ring of strobe dots spins round the rim.
// Bass makes the record thump and lights the halo behind it.
precision highp float;
//!iChannel2 "stylus.png"
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel0;
uniform sampler2D iChannel1;
uniform sampler2D iChannel2; // stylus.png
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

void main() {
    vec4 stylusTex = texture2D(iChannel2, vUV);
    float asp = iResolution.x / iResolution.y;
    vec2 p = (vUV - 0.5) * 2.0;
    p.x *= asp;
    float t = iTime;
    float bass = getBass();
    float treble = getTreble();

    float R = 0.82 * (1.0 + bass * 0.025);
    float r = length(p);
    float a = atan(p.y, p.x);
    float rr = r / R;

    // disco room behind the record: glow, plus a few drifting light spots
    vec3 col = mix(vec3(0.05, 0.0, 0.11), vec3(0.0, 0.0, 0.03), clamp(r * 0.5, 0.0, 1.0));
    col += neon(0.88 + 0.08 * sin(t * 0.3)) * exp(-max(r - R, 0.0) * 4.0) * step(R, r) * (0.18 + bass * 0.60);
    vec2 wq = p * 2.4 + vec2(t * 0.12, t * 0.05);
    vec2 wid = floor(wq);
    float wh = hash21(wid);
    col += neon(wh * 1.4 + t * 0.03) * smoothstep(0.22, 0.04, length(fract(wq) - 0.5)) * step(0.55, hash21(wid + 4.4)) * 0.12 * (0.4 + treble);

    if (rr < 1.0) {
        // ---------- the vinyl ----------
        vec3 vin = vec3(0.022, 0.018, 0.035);
        float gr = 0.5 + 0.5 * sin(r * 140.0);                         // fine grooves
        vin += vec3(0.022) * gr;

        // twelve tracks, each lit by its own frequency
        float bt = (rr - 0.36) / (0.95 - 0.36) * 12.0;
        float inBand = step(0.0, bt) * step(bt, 12.0);
        float bi = floor(bt);
        float bf = fract(bt);
        float lv = clamp(lvl(0.01 + 0.62 * (bi / 12.0) * (bi / 12.0)) * (1.0 + 1.0 * bi / 12.0), 0.0, 1.2 + bass);
        vec3 tint = neon(0.92 - bi * 0.055 + 0.03 * sin(t * 0.3));
        float body = smoothstep(0.0, 0.10, bf) * smoothstep(0.0, 0.10, 1.0 - bf);
        vin += tint * lv * (0.30 + 0.70 * gr * gr) * body * 1.1 * inBand;
        vin += tint * smoothstep(0.07, 0.0, bf) * 0.28 * inBand;       // the bright gap between tracks

        // light from the room sliding across the grooves: two fixed rainbow wedges
        float sh = pow(abs(sin(a * 2.0 - 0.7)), 10.0);
        vin += neon(a * 0.3183 + rr * 0.4 + t * 0.02) * sh * (0.20 + 0.22 * gr) * (0.6 + bass * 0.6);

        // a ring of strobe dots spinning round the rim
        float da = fract((a + t * 1.2) / TAU * 72.0);
        float dots = smoothstep(0.40, 0.22, abs(da - 0.5)) * step(0.972, rr) * step(rr, 0.994);
        vin += vec3(1.0, 0.95, 0.8) * dots * 0.7;

        // shiny edge
        vin += vec3(0.8, 0.8, 1.0) * smoothstep(0.985, 1.0, rr) * 0.25;

        // the label: spinning stripes in hot pink and gold
        float labR = 0.30;
        float stripes = step(0.5, fract((a + t * 1.0) / TAU * 8.0));
        vec3 lab = mix(vec3(1.0, 0.10, 0.60), vec3(1.0, 0.75, 0.10), stripes);
        lab *= 0.75 + 0.45 * (1.0 - rr / labR);
        lab += vec3(1.0, 0.9, 0.8) * smoothstep(0.012, 0.0, abs(rr - labR * 0.62)) * 0.5;   // ring on the label
        lab *= 0.9 + 0.3 * bass;
        float labMask = smoothstep(labR, labR - 0.01, rr);
        vin = mix(vin, lab, labMask);

        // spindle hole
        vin = mix(vin, vec3(0.02, 0.0, 0.04), smoothstep(0.035, 0.028, rr));

        float edge = smoothstep(1.0, 0.99, rr);
        col = mix(col, vin, edge);
    }

    col *= 1.0 - 0.22 * dot(vUV - 0.5, vUV - 0.5) * 4.0;
    vec3 finalCol = col / (1.0 + col * 0.28);

    // Remove white background (works even if PNG has no alpha channel or white background)
    float luma = dot(stylusTex.rgb, vec3(0.299, 0.587, 0.114));
    float notWhite = 1.0 - smoothstep(0.75, 0.95, luma);
    float alpha = stylusTex.a * notWhite;

    finalCol = mix(finalCol, stylusTex.rgb, alpha);
    gl_FragColor = vec4(finalCol, 1.0);
}