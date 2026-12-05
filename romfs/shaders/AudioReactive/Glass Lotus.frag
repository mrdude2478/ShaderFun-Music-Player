// Glass Lotus - a mandala of translucent glass petals
// Eight layers of petals, one per frequency band: the bass opens the inner petals,
// the treble flutters the outer ones. Each layer slowly turns the opposite way to its neighbour.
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

float getTreble() {
    float s = 0.0;
    for (int i = 0; i < 6; i++) s += spec(0.5 + float(i) * 0.08);
    return s / 6.0;
}

vec3 tanh3(vec3 x) {
    vec3 e = exp(-2.0 * abs(x));
    return sign(x) * (1.0 - e) / (1.0 + e);
}

float hash21(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }

void main() {
    vec2 p = (vUV - 0.5) * 2.0;
    p.x *= iResolution.x / iResolution.y;
    float t = iTime;
    float bass = getBass();
    float treble = getTreble();

    float r = length(p);
    float a = atan(p.y, p.x);

    // night background with a violet glow and a few stars
    vec3 col = mix(vec3(0.08, 0.0, 0.07), vec3(0.06, 0.0, 0.12), exp(-r * 1.1));
    //vec2 sp = p * 18.0;
    //float sr = hash21(floor(sp));
    //col += vec3(0.8, 0.9, 1.0) * step(0.965, sr) * smoothstep(0.25, 0.0, length(fract(sp) - 0.5)) * (0.4 + 0.6 * sin(t * 2.0 + sr * 50.0));

    for (int ii = 0; ii < 8; ii++) {
        float i = float(ii);
        float u = i / 6.0;
        float band = clamp(spec(0.012 + 0.55 * u * u) * (1.1 + 1.8 * u), 0.0, 1.0);

        float petals = 6.0 + 2.0 * mod(i, 2.0);                  // 6 / 8 petals alternate
        float dir = mod(i, 2.0) * 2.0 - 1.0;
        float rot = t * (0.10 + 0.02 * i) * dir + i * 0.45;
        float cs = abs(cos(petals * 0.5 * (a + rot)));
        float shape = mix(cs, cs * cs, mod(i, 2.0));   // odd layers get sharper tips

        float R = (0.11 + 0.132 * i) * (0.50 + 0.55 * shape) * (1.0 + 0.30 * band);
        float dr = r - R;

        vec3 c = (cos(i * 0.85 + t * 0.05 + vec3(0.0, 1.0, 2.0)) * 0.5 + 0.5) * 1.2;

        float edge = 0.011 / (abs(dr) + 0.011);                  // glowing glass edge
        float inner = exp(-max(-dr, 0.0) * 11.0) * step(dr, 0.0); // glass fill hugging the edge

        col += c * (edge * (0.30 + band * 1.1) + inner * (0.10 + band * 0.55)) * 0.55;
    }
    
    // shockwaves rolling outward
    float ph = fract(r * 1.1 - t * 0.40);
    float ring1 = smoothstep(0.05, 0.0, abs(ph - 0.5));
    float ring2 = smoothstep(0.09, 0.2, abs(ph - 0.5));
    col += vec3(cos(bass), sin(bass), bass) * ring1 * exp(-r * 1.4) * (0.06 + bass * 0.8);
    col += vec3(sin(bass), cos(bass), bass) * ring2 * exp(-r * 1.4) * (0.06 + bass * 0.4);

    // glowing heart of the lotus
    col += vec3(1.0, 0.75, 0.35) * exp(-r * 12.0) * (0.5 + bass * 2.2);
    col += vec3(1.0, 0.95, 0.9) * exp(-r * 40.0) * (0.6 + bass);

    col = tanh3(col * 1.1);
    col *= 1.0 - 0.20 * dot(vUV - 0.5, vUV - 0.5) * 4.0;
    gl_FragColor = vec4(col, 1.0);
}
