// Neon Stained Glass - drifting crystal cells, every cell is tied to a spectrum bin
// Loud bins flash their cell to white-hot, beats make the cells wobble
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel0; // waveform
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

#define TAU 6.28318530718

float spec(float x) {
    return texture2D(iChannel1, vec2(clamp(x, 0.0, 0.99), 0.0)).r;
}

float getBass() {
    float s = 0.0;
    for (int i = 0; i < 5; i++) s += spec(float(i) / 50.0);
    return s * 0.2;
}

float getTreble() {
    float s = 0.0;
    for (int i = 0; i < 6; i++) s += spec(0.5 + float(i) * 0.08);
    return s / 6.0;
}

vec2 hash22(vec2 p) {
    p = vec2(dot(p, vec2(127.1, 311.7)), dot(p, vec2(269.5, 183.3)));
    return fract(sin(p) * 43758.5453);
}

float hash21(vec2 p) {
    return fract(sin(dot(p, vec2(41.7, 289.3))) * 43758.5453);
}

// pure, fully saturated hue wheel -> fluorescent colours
vec3 neon(float h) {
    vec3 k = clamp(abs(mod(h * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
    return k;
}

mat2 rot(float a) {
    float c = cos(a), s = sin(a);
    return mat2(c, -s, s, c);
}

void main() {
    vec2 uv = (vUV - 0.5) * 2.0;
    uv.x *= iResolution.x / iResolution.y;
    float t = iTime;

    float bass = getBass();
    float treble = getTreble();

    // slow rotating drift
    vec2 p = rot(t * 0.04) * uv * (3.4 + 0.3 * sin(t * 0.2)) + vec2(t * 0.10, t * 0.06);

    vec2 ip = floor(p);
    vec2 fp = fract(p);

    float wob = 0.22 + bass * 0.18; // max 0.40 keeps points inside the 3x3 search

    float d1 = 8.0;
    float d2 = 8.0;
    vec2 id1 = vec2(0.0);
    vec2 toPt = vec2(0.0);

    for (int j = -1; j <= 1; j++) {
        for (int i = -1; i <= 1; i++) {
            vec2 g = vec2(float(i), float(j));
            vec2 o = hash22(ip + g);
            vec2 mv = 0.5 + wob * sin(t * (0.6 + o.yx * 1.1) + TAU * o);
            vec2 rv = g + mv - fp;
            float d = dot(rv, rv);
            if (d < d1) {
                d2 = d1;
                d1 = d;
                id1 = ip + g;
                toPt = rv;
            } else if (d < d2) {
                d2 = d;
            }
        }
    }

    float F1 = sqrt(d1);
    float F2 = sqrt(d2);
    float edge = F2 - F1; // 0 on borders

    // each cell listens to one spectrum bin
    float rnd = hash21(id1);
    float s = spec(0.01 + 0.62 * rnd * rnd);
    s = clamp(pow(s * 1.25, 1.2), 0.0, 1.2);

    vec3 base = neon(fract(rnd * 1.7 + t * 0.03 + bass * 0.05));

    // smooth bevel: lit from the top-left, brighter toward the nucleus
    float bevel = 0.80 + 0.35 * dot(toPt, vec2(-0.6, 0.8));
    float nucleus = 1.0 - smoothstep(0.0, 0.75, F1);

    vec3 col = base * (0.26 + s * 0.90) * bevel;
    col += base * nucleus * (0.08 + s * 0.55);
    // white-hot flash on loud bins
    col += vec3(1.0, 0.98, 0.92) * smoothstep(0.55, 1.1, s) * nucleus * nucleus * 0.9;

    // inner neon rim just inside each lead line
    float rim = smoothstep(0.03, 0.07, edge) * (1.0 - smoothstep(0.07, 0.20, edge));
    col += base * rim * (0.35 + s * 0.9 + treble * 0.6);

    // dark lead line with a bright wire down the middle
    float lead = 1.0 - smoothstep(0.0, 0.045, edge);
    col = mix(col, vec3(0.01, 0.0, 0.03), lead * 0.95);
    float wire = smoothstep(0.012, 0.0, edge);
    vec3 wireCol = mix(vec3(0.0, 0.95, 1.0), vec3(1.0, 0.1, 0.8), 0.5 + 0.5 * sin(rnd * 20.0 + t));
    col += wireCol * wire * (0.4 + treble * 1.4);
    col += wireCol * exp(-edge * 9.0) * 0.10 * (0.4 + treble);

    col *= 1.0 - 0.22 * dot(uv * 0.6, uv * 0.6);
    col = col / (1.0 + col * 0.4);
    gl_FragColor = vec4(col, 1.0);
}
