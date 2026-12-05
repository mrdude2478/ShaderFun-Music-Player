// Club Beams - moving-head spotlights sweeping a hazy stage
// Seven lights hang from the rig. Each swings on its own rhythm and follows its own frequency:
// louder band = brighter, wider beam. Where a beam meets the floor it leaves a pool of light.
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

vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

void main() {
    float asp = iResolution.x / iResolution.y;
    vec2 p = (vUV - 0.5) * 2.0;
    p.x *= asp;
    float t = iTime;
    float bass = getBass();

    float yFloor = -0.72;

    // dark club with drifting haze
    vec3 col = mix(vec3(0.03, 0.0, 0.08), vec3(0.0, 0.0, 0.03), vUV.y);
    float haze = 0.75 + 0.25 * sin(p.x * 3.0 + t * 0.3 + sin(p.y * 4.0 + t * 0.2) * 1.5);
    col += vec3(0.10, 0.0, 0.16) * haze * 0.5 * smoothstep(yFloor - 0.05, 0.2, p.y);

    for (int i = 0; i < 7; i++) {
        float fi = float(i);
        float q = fi / 6.0;
        float band = clamp(lvl(0.012 + 0.55 * q * q) * (1.1 + 1.6 * q), 0.0, 1.2);

        vec2 F = vec2((q * 2.0 - 1.0) * asp * 0.86, 1.04);          // fixture position on the rig
        float a = sin(t * (0.35 + 0.09 * fi) + fi * 1.9) * 0.80;      // swing angle from straight down
        vec2 dir = vec2(sin(a), -cos(a));

        vec2 v = p - F;
        float dist = length(v);
        float along = dot(v, dir);
        float lateral = v.x * dir.y - v.y * dir.x;

        float w = 0.020 + dist * (0.032 + 0.050 * band);              // the beam widens with distance and loudness
        float beam = exp(-(lateral * lateral) / (w * w)) * step(0.0, along) / (1.0 + dist * 0.55);

        vec3 c = neon(0.80 + fi * 0.145 + t * 0.03);
        float core = exp(-(lateral * lateral) / (w * w * 0.12)) * step(0.0, along) / (1.0 + dist * 0.55);
        col += c * beam * (0.20 + 1.5 * band) * haze;
        col += mix(c, vec3(1.0), 0.5) * core * (0.10 + 0.55 * band);   // bright thin core of the beam

        // pool of light where the beam hits the floor
        float th = (yFloor - F.y) / dir.y;
        vec2 hit = F + dir * th;
        vec2 pq = vec2((p.x - hit.x) / (0.20 + 0.10 * band), (p.y - yFloor) / 0.050);
        col += c * exp(-dot(pq, pq)) * (0.30 + 1.2 * band);

        // the fixture itself
        col += c * exp(-dist * 26.0) * (0.5 + band);
    }

    // glossy floor: darker, with a soft sheen
    float fl = smoothstep(yFloor + 0.04, yFloor - 0.04, p.y);
    col = mix(col, col * 0.55 + vec3(0.02, 0.0, 0.05), fl);
    col += vec3(0.8, 0.2, 0.7) * exp(-abs(p.y - yFloor) * 55.0) * (0.10 + bass * 0.25);

    // lighting truss along the top
    col = mix(col, vec3(0.02), smoothstep(0.012, 0.0, abs(p.y - 0.985)) * 0.9);

    col *= 1.0 - 0.25 * dot(vUV - 0.5, vUV - 0.5) * 4.0;
    gl_FragColor = vec4(col / (1.0 + col * 0.30), 1.0);
}
