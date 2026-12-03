// Neon Lava Lamp - fluorescent metaballs with glowing rims and contour rings
// Light: 6 balls, no textures, no noise
precision highp float;
//!scroller off
//!audio off

uniform vec3 iResolution;
uniform float iTime;
varying vec2 vUV;

vec3 neon(float h) {
    return clamp(abs(mod(fract(h) * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
}

void main() {
    vec2 uv = (vUV - 0.5) * 2.0;
    float asp = iResolution.x / iResolution.y;
    uv.x *= asp;
    float t = iTime * 0.6;

    float field = 0.0;
    for (int i = 0; i < 6; i++) {
        float fi = float(i);
        vec2 c = vec2(sin(t * (0.27 + 0.10 * fi) + fi * 1.7) * 0.55 * asp,
                      cos(t * (0.21 + 0.08 * fi) + fi * 2.3) * 0.55);
        float r = 0.30 + 0.07 * sin(t * 0.9 + fi * 2.0);
        vec2 d = uv - c;
        field += r * r / (dot(d, d) + 0.02);
    }

    // background: slow deep violet -> blue gradient
    vec3 col = mix(vec3(0.05, 0.0, 0.12), vec3(0.0, 0.04, 0.20), vUV.y);
    col += neon(0.75 + t * 0.03) * 0.04;

    // outer glow around the blobs
    float glow = smoothstep(0.15, 1.0, field);
    col += neon(0.85 + t * 0.05) * glow * 0.35;

    // body: pink -> orange -> yellow as the field gets denser
    float body = smoothstep(1.0, 1.04, field);
    vec3 bodyCol = mix(vec3(1.0, 0.05, 0.55), vec3(1.0, 0.45, 0.0), smoothstep(1.0, 2.2, field));
    bodyCol = mix(bodyCol, vec3(1.0, 0.95, 0.2), smoothstep(2.2, 4.5, field));
    col = mix(col, bodyCol, body);

    // bright cyan rim + soft inner rim
    float rim = exp(-abs(field - 1.0) * 14.0);
    col += vec3(0.0, 1.0, 0.95) * rim * 0.9;

    // contour rings inside the body
    float ring = smoothstep(0.09, 0.0, abs(fract(sqrt(field) * 1.6) - 0.5) - 0.40) * body;
    col += vec3(1.0, 1.0, 0.8) * ring * 0.25;

    col *= 1.0 - 0.25 * dot(uv * 0.5, uv * 0.5);
    gl_FragColor = vec4(col / (1.0 + col * 0.25), 1.0);
}
