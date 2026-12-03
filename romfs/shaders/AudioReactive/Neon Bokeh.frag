// Neon Bokeh - dreamy out-of-focus city lights drifting upward
// Four parallax layers of soft, glowing lights. Every light listens to its own frequency:
// it swells and brightens when its note plays.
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

vec2 hash22(vec2 p) {
    p = vec2(dot(p, vec2(127.1, 311.7)), dot(p, vec2(269.5, 183.3)));
    return fract(sin(p) * 43758.5453);
}

vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

// a small curated palette: cyan, magenta, hot pink, amber
float pickHue(float r) {
    float i = floor(r * 4.0);
    float h = 0.53;
    h = mix(h, 0.83, step(0.5, i));
    h = mix(h, 0.96, step(1.5, i));
    h = mix(h, 0.09, step(2.5, i));
    return h;
}

void main() {
    float asp = iResolution.x / iResolution.y;
    vec2 p = (vUV - 0.5) * 2.0;
    p.x *= asp;
    float t = iTime;
    float bass = getBass();

    // night backdrop: indigo to deep teal, with big soft pools of city glow
    vec3 col = mix(vec3(0.035, 0.0, 0.10), vec3(0.0, 0.06, 0.11), vUV.y);
    float pool = 0.5 + 0.5 * sin(p.x * 1.3 + sin(p.y * 1.7 + t * 0.07) * 1.5 + t * 0.05);
    col += neon(0.86 + 0.1 * sin(t * 0.05)) * 0.10 * pool * (0.5 + bass);

    for (int l = 0; l < 4; l++) {
        float fl = float(l);
        float ang = 0.45 * fl + 0.3;                              // each layer's grid is rotated differently
        mat2 rm = mat2(cos(ang), -sin(ang), sin(ang), cos(ang));
        float scale = 1.5 + fl * 0.9;                             // far layers: smaller, more numerous lights
        vec2 q = rm * p * scale + vec2(sin(t * 0.07 + fl) * 0.6, t * (0.07 + 0.04 * fl)) + fl * 17.3;
        vec2 id = floor(q);
        vec2 f = fract(q);

        vec2 h = hash22(id + fl * 31.7);
        vec2 h2 = hash22(id * 1.7 + 9.1 + fl);
        float present = step(0.30, fract(h.x * 7.7 + h.y * 3.1));  // not every cell holds a light

        vec2 ctr = 0.5 + (h - 0.5) * 0.20;
        float level = clamp(lvl(0.01 + 0.62 * h2.y * h2.y) * (1.0 + 1.6 * h2.y), 0.0, 1.0);
        float rad = (0.12 + 0.18 * h2.x) * (1.0 + 0.25 * level);

        // camera-aperture look: a rounded hexagon
        vec2 qq = abs(f - ctr);
        float hex = max(qq.x * 0.866 + qq.y * 0.5, qq.y);
        float d = mix(length(f - ctr), hex, 0.45);

        float soft = 0.045 + 0.030 * (3.0 - fl);                  // nearest layer is the most out of focus
        float disc = smoothstep(rad, rad - soft, d);
        float edge = smoothstep(rad - 0.12, rad - soft * 0.5, d) * disc;   // bokeh discs are brighter at the rim
        float shapeV = disc * (0.40 + 0.70 * edge);

        float tw = 0.78 + 0.22 * sin(t * (0.6 + h.y * 2.0) + h.x * 30.0);
        float pulse = 0.10 + 1.9 * level;                         // each light brightens with its own note
        vec3 c = neon(pickHue(h.x) + 0.012 * sin(t * 0.3 + h.y * 9.0));
        col += c * shapeV * pulse * tw * present * (0.76 - 0.08 * fl);
    }

    col *= 1.0 - 0.25 * dot(vUV - 0.5, vUV - 0.5) * 4.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.35), 1.0);
}
