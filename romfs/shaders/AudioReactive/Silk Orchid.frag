// Silk Orchid - inspired by XorDev's "Rocaille"
// Rocaille's warped-silk glow, folded into a mirror-symmetric orchid.
// Each of the 8 colour layers is driven by its own slice of the spectrum
// (deep reds for the bass up to cool blues for the treble); bass makes the flower breathe.
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

float spec(float x) {
    return texture2D(iChannel1, vec2(clamp(x, 0.0, 0.99), 0.0)).r;
}

float getBass() {
    float s = 0.0;
    for (int i = 0; i < 5; i++) s += spec(float(i) / 50.0);
    return s * 0.2;
}

vec3 tanh3(vec3 x) {
    vec3 e = exp(-2.0 * abs(x));
    return sign(x) * (1.0 - e) / (1.0 + e);
}

void main() {
    vec2 p = (vUV - 0.5) * 2.0;
    p.x *= iResolution.x / iResolution.y;
    float t = iTime;
    float bass = getBass();

    p.x = abs(p.x);                              // bilateral symmetry
    p *= 3.3 - bass * 0.7;                       // breathing zoom
    float ra = 0.35 * sin(t * 0.13);
    p = mat2(cos(ra), -sin(ra), sin(ra), cos(ra)) * p;

    vec3 O = vec3(0.0);
    for (int ii = 0; ii < 8; ii++) {
        float i = float(ii);
        float u = i / 7.0;

        // this layer's frequency band (tilted so the treble layers still show up)
        float band = clamp(spec(0.012 + 0.55 * u * u) * (1.1 + 1.8 * u), 0.0, 1.0);

        // turbulence: domain warp, as in Rocaille
        vec2 v = p;
        for (int ff = 0; ff < 5; ff++) {
            float f = float(ff) + 1.0;
            v += sin(v.yx * f + i + t * 0.6) / f;
        }

        // Rocaille's cosine colour ramp, attenuated by 1/length for the silky glow
        vec3 c = cos(i + vec3(0.0, 1.0, 2.0)) + 1.0;
        O += c * (0.055 + 0.15 * pow(band, 0.8)) / length(v);
    }

    O = tanh3(O * O * 1.1);
    O *= 1.0 - 0.18 * dot(vUV - 0.5, vUV - 0.5) * 4.0;
    gl_FragColor = vec4(O, 1.0);
}
