// Neon Flames - fluorescent fire, every tongue of flame follows its own frequency
// A cool cyan-violet back row and a hot yellow-pink front row. Loud notes shoot the flames up,
// bass lights the floor, treble throws sparks.
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

// ---- audio tuning ----
#define GAIN 2.0
#define CURVE 0.75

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

void main() {
    float asp = iResolution.x / iResolution.y;
    vec2 uv = vUV;
    float t = iTime;
    float bass = getBass();
    float treble = getTreble();

    // dark smoky backdrop that the fire lights up
    vec3 col = mix(vec3(0.07, 0.0, 0.12), vec3(0.0, 0.0, 0.04), uv.y);

    for (int l = 0; l < 2; l++) {
        float fl = float(l);
        float N = 9.0 + 7.0 * fl;                            // back row: fewer, broader flames
        float off = fl * 0.37;
        float xs = uv.x * N + off;
        float id = floor(xs);
        float dx = fract(xs) - 0.5;
        float xc = (id + 0.5 - off) / N;
        float um = abs(xc * 2.0 - 1.0);                      // mirrored: bass in the middle

        float level = clamp(lvl(0.01 + 0.65 * um * um) * (1.0 + 1.2 * um), 0.0, 1.0);
        float H = (0.12 + 0.70 * level) * (1.0 - 0.12 * (1.0 - fl));
        float v = uv.y / H;                                  // 0 at the floor, 1 at the tip

        // the flame licks sideways as it rises
        float wob = (0.18 * sin(v * 6.5 - t * 5.5 + id * 1.9 + fl * 2.0)
                   + 0.10 * sin(v * 13.0 - t * 8.0 + id * 3.1)) * v;
        float ddx = dx + wob;

        // fat at the base, tapering to a rounded tip
        float w = 0.49 * pow(max(1.0 - v, 0.0), 0.55) + 0.01;
        float inFlame = step(0.0, v) * step(v, 1.0);
        float body = smoothstep(w, w * 0.25, abs(ddx)) * inFlame;
        float inner = clamp(1.0 - abs(ddx) / w, 0.0, 1.0);
        float heat = clamp(inner * (1.0 - v) * 1.5, 0.0, 1.0);       // hottest at the base, in the middle

        // hot yellow-white at the root, through hot pink, to violet at the edges and tip
        vec3 fc = mix(vec3(0.35, 0.05, 0.95), vec3(1.0, 0.10, 0.55), smoothstep(0.0, 0.40, heat));
        fc = mix(fc, vec3(1.0, 0.78, 0.10), smoothstep(0.35, 0.75, heat));
        fc = mix(fc, vec3(1.0), smoothstep(0.90, 1.0, heat));
        if (l == 0) {
            // the back row burns cool: violet, blue, cyan
            fc = mix(vec3(0.20, 0.0, 0.80), vec3(0.0, 0.55, 1.0), smoothstep(0.0, 0.40, heat));
            fc = mix(fc, vec3(0.15, 1.0, 0.90), smoothstep(0.35, 0.75, heat));
            fc = mix(fc, vec3(1.0), smoothstep(0.90, 1.0, heat));
        }

        float weight = (l == 0) ? 0.55 : 1.0;
        col += fc * body * (0.60 + 0.70 * level) * weight;
        col += fc * exp(-abs(ddx) * 4.0) * (1.0 - clamp(v, 0.0, 1.0)) * step(0.0, v) * 0.07 * weight;
    }

    // sparks rising from the fire
    for (int k = 0; k < 2; k++) {
        float fk = float(k);
        vec2 eq = vec2(uv.x * asp * (14.0 + 9.0 * fk), uv.y * (8.0 + 4.0 * fk) - t * (1.4 + 0.8 * fk));
        vec2 eid = floor(eq);
        vec2 ef = fract(eq);
        float er = hash21(eid + fk * 17.0);
        vec2 ec = vec2(0.5 + 0.3 * sin(t * 2.0 + er * 30.0), 0.5);
        float ember = smoothstep(0.14, 0.0, length(ef - ec)) * step(0.88, er);
        vec3 ecol = mix(vec3(1.0, 0.85, 0.25), vec3(1.0, 0.2, 0.65), fk);
        col += ecol * ember * (0.2 + treble * 1.6) * smoothstep(0.0, 0.25, uv.y);
    }

    // glow on the floor
    col += vec3(1.0, 0.2, 0.6) * exp(-uv.y * 11.0) * (0.12 + bass * 0.45);

    col *= 1.0 - 0.22 * dot(uv - 0.5, uv - 0.5) * 4.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.30), 1.0);
}
