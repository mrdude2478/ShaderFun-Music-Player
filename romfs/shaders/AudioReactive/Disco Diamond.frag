// Disco Diamond - a brilliant-cut gem throwing rainbow light
// Four rings of facets (table, star, kite, girdle) each follow their own slice of the spectrum.
// A light turns around the gem, so facets flash white as it passes. Treble sparkles, bass swells the gem.
precision highp float;
//!scroller off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1; // spectrum
varying vec2 vUV;

// ---- audio tuning ----
#define GAIN 3.5     // sensitivity: raise if it's too calm, lower if it's always maxed
#define CURVE 0.65   // below 1.0 lifts quiet sounds
// ---- ring spin speeds (radians per second; negative = turns the other way) ----
#define SPIN_TABLE  0.40    // centre ring
#define SPIN_STAR  -0.20
#define SPIN_KITE   0.20
#define SPIN_GIRDLE -0.10   // outer ring
#define PI 3.14159265359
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

float hash11(float n) { return fract(sin(n * 127.1) * 43758.5453); }

vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

void main() {
    float asp = iResolution.x / iResolution.y;
    vec2 p = (vUV - 0.5) * 2.0;
    p.x *= asp;
    float t = iTime;
    float bass = getBass();
    float treble = getTreble();

    // slow spin and a bass swell
    float spin = t * 0.12;
    vec2 q = mat2(cos(spin), -sin(spin), sin(spin), cos(spin)) * p;
    q /= 1.0 + bass * 0.05;

    float r = length(q);
    float a = atan(q.y, q.x) + PI;                    // 0 .. TAU
    float seg = TAU / 8.0;
    float ro = r * cos(mod(a, seg) - seg * 0.5);      // octagon-shaped "radius": constant along each octagonal ring

    // backdrop: deep violet with a glow behind the gem
    vec3 col = mix(vec3(0.05, 0.0, 0.10), vec3(0.0, 0.0, 0.03), clamp(r * 0.6, 0.0, 1.0));
    col += vec3(0.6, 0.1, 0.9) * exp(-r * 2.0) * (0.10 + bass * 0.35);

    float G = 0.80;                                   // outer edge of the gem
    if (ro < G) {
        // which ring of facets are we in?
        float zT = step(0.24, ro);
        float zS = step(0.44, ro);
        float zK = step(0.66, ro);
        float z = zT + zS + zK;                       // 0 table, 1 star, 2 kite, 3 girdle

        // each ring of facets turns at its own speed (and its own direction); the octagonal ring edges stay put
        float zspd = (z < 0.5) ? SPIN_TABLE : ((z < 1.5) ? SPIN_STAR : ((z < 2.5) ? SPIN_KITE : SPIN_GIRDLE));
        float af = a + zspd * t;

        // facet id: eight wedges in the table, sixteen triangles elsewhere (the kite ring is shifted half a step)
        float step16 = seg * 0.5;
        float shift = (z == 2.0) ? step16 * 0.5 : 0.0;
        float fcoord = (z == 0.0) ? af / seg : (af + shift) / step16;
        float fid = floor(fcoord);
        float ffr = fract(fcoord);

        // each facet is lit as the light turns round the gem
        float phi = (z == 0.0) ? (fid + 0.5) * seg : (fid + 0.5) * step16 - shift;
        float Lt = t * 1.2;
        float I = pow(0.5 + 0.5 * cos(phi - Lt), 3.0) + 0.6 * pow(0.5 + 0.5 * cos(phi - Lt * 0.7 + 2.2), 3.0);
        I = clamp(I, 0.0, 1.4);

        // ring -> frequency band
        float bx = 0.02 + 0.14 * z * z;
        float band = clamp(lvl(bx) * (1.0 + 0.5 * z), 0.0, 1.2);

        float nf = (z == 0.0) ? 8.0 : 16.0;
        float hue = mod(fid, nf) / nf + z * 0.13 + t * 0.05;
        float tilt = 0.45 + 0.17 * z;
        vec3 fc = mix(neon(hue), vec3(1.0), clamp(I * 0.40, 0.0, 0.55));
        fc *= (tilt + 0.55 * I) * (0.45 + band * 0.95);
        fc *= 0.74 + 0.50 * ffr;                       // gradient across each facet, so it reads as cut glass

        // bright edges between the facets
        float wid = (z == 0.0) ? seg : step16;
        float dEdge = min(ffr, 1.0 - ffr) * r * wid;
        float zEdge = min(min(abs(ro - 0.24), abs(ro - 0.44)), min(abs(ro - 0.66), abs(ro - 0.78)));
        float lines = smoothstep(0.006, 0.0, dEdge) + smoothstep(0.006, 0.0, zEdge);
        fc += vec3(1.0, 0.95, 1.0) * clamp(lines, 0.0, 1.0) * (0.35 + treble * 0.8);

        col = fc;
    } else {
        // fire: rainbow rays shooting out of the gem
        float rays = pow(abs(sin(a * 12.0 + t * 0.4)), 8.0);
        vec3 rc = neon(a / TAU * 2.0 + t * 0.05);
        col += rc * rays * exp(-(ro - G) * 2.6) * (0.15 + treble * 0.95);
        col += neon(0.80 + t * 0.03) * exp(-(ro - G) * 7.0) * (0.25 + bass * 0.7);
    }

    // twinkling four-point sparkles on the gem
    for (int k = 0; k < 4; k++) {
        float fk = float(k);
        float cyc = floor(t * 1.6 + fk * 0.37);
        float age = fract(t * 1.6 + fk * 0.37);
        vec2 c = (vec2(hash11(cyc * 3.1 + fk * 7.3), hash11(cyc * 5.7 + fk * 2.9)) - 0.5) * 1.3;
        vec2 d = p - c;
        float flare = exp(-abs(d.x) * 70.0) * exp(-abs(d.y) * 7.0) + exp(-abs(d.y) * 70.0) * exp(-abs(d.x) * 7.0);
        flare += exp(-length(d) * 45.0);
        col += vec3(1.0) * flare * (1.0 - age) * (1.0 - age) * (0.15 + treble * 1.5);
    }

    col *= 1.0 - 0.22 * dot(vUV - 0.5, vUV - 0.5) * 4.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.28), 1.0);
}
