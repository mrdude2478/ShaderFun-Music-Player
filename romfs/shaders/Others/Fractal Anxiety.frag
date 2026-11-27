// Fractal orbit-trap with palette coloring
// Converted for ShaderFun (Nintendo Switch, GLSL ES 2.0)
// Based on the original "array index" demo shader.

precision highp float;

uniform vec3  iResolution;
uniform float iTime;

// --- Palette (7 colors, stored at file scope so the getter functions can read it) ---
vec3 palette[7];

// Pick a palette color based on a float (cycles via mod 7)
vec3 getcolor(float c) {
    c = mod(c, 7.0);
    vec3 color = vec3(0.0);
    for (int i = 0; i < 7; i++) {
        if (float(i) - c <= 0.0) {
            color = palette[i];
        }
    }
    return color;
}

// Gradient version: smoothly mixes between adjacent palette colors
// ES 2.0 has no dynamic array indexing, so the "next" color is resolved
// via unrolled if-statements rather than palette[(i+1)%7].
vec3 getsmcolor(float c, float s) {
    s *= 0.5;
    c = mod(c - 0.5, 7.0);
    vec3 color1 = vec3(0.0);
    vec3 color2 = vec3(0.0);

    for (int i = 0; i < 7; i++) {
        if (float(i) - c <= 0.0) {
            color1 = palette[i];
            // Manual "next" lookup (i is compile-time constant per unrolled iteration)
            color2 = palette[0];                  // default: wrap from i=6 back to 0
            if (i == 0) color2 = palette[1];
            if (i == 1) color2 = palette[2];
            if (i == 2) color2 = palette[3];
            if (i == 3) color2 = palette[4];
            if (i == 4) color2 = palette[5];
            if (i == 5) color2 = palette[6];
        }
    }
    return mix(color1, color2, smoothstep(0.5 - s, 0.5 + s, fract(c)));
}

void main() {
    // Define the palette (float literals for strict ES 2.0)
    palette[6] = vec3(255.0,   0.0,   0.0) / 255.0;
    palette[5] = vec3(255.0, 127.0,   0.0) / 255.0;
    palette[4] = vec3(255.0, 255.0,   0.0) / 255.0;
    palette[3] = vec3(150.0,  50.0,  50.0) / 255.0;
    palette[2] = vec3(  0.0,  50.0,  50.0) / 255.0;
    palette[1] = vec3( 75.0,   0.0, 130.0) / 255.0;
    palette[0] = vec3(143.0,   0.0, 255.0) / 255.0;

    // Centered, aspect-correct screen coordinates
    vec2 uv = gl_FragCoord.xy / iResolution.xy;
    vec2 p = uv - 0.5;
    p.x *= iResolution.x / iResolution.y;

    // --- Orbit-trap fractal ---
    float a = iTime * 0.075;
    float b = iTime * 60.0;
    float ot = 1000.0;
    mat2 rot = mat2(cos(a), sin(a), -sin(a), cos(a));
    p += sin(b) * 0.005;

    float l = length(p);

    for (int i = 0; i < 20; i++) {
        p *= rot;
        p = abs(p) * 1.2 - 1.0;
        ot = min(ot, abs(dot(p, p) - sin(b + l * 20.0) * 0.015 - 0.15));
    }

    // Normalize orbit trap to [0, 1]
    ot = max(0.0, 0.1 - ot) / 0.1;

    // Color the fractal by the orbit-trap value
    vec3 color = getsmcolor(ot * 4.0 + l * 10.0 - iTime * 7.0, 1.0);

    // Slight brightness variation where dot(p,p) is small (darker interior)
    color *= 1.0 - 0.4 * step(0.5, 1.0 - dot(p, p));

    // Desaturate slightly
    color = mix(vec3(length(color)) * 0.5, color, 0.6);

    // Radial darkening
    color *= 1.0 - pow(l * 1.1, 5.0);

    // Center glow (bright core)
    color += pow(max(0.0, 0.2 - l) / 0.2, 3.0) * 1.2;

    // Fade-in on load
    gl_FragColor = vec4(color, 1.0) * min(1.0, iTime * 0.3);
}