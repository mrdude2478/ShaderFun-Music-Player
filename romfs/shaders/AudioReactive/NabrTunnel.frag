// nabr
// https://www.shadertoy.com/view/4ltcDj
// License Creative Commons Attribution-NonCommercial-ShareAlike 3.0 Unported License.
// https://creativecommons.org/licenses/by-nc-sa/3.0/
// Converted for ShaderFun (Nintendo Switch, GLSL ES 2.0)
// - texelFetch() replaced with texture2D(iChannel0, ...)
// - #define _ macro replaced with local vec2 (uses gl_FragCoord)
// - fragColor -> gl_FragColor

precision highp float;

uniform vec3      iResolution;
uniform float     iTime;
uniform sampler2D iChannel0;   // waveform

#define pi  3.14159265359
#define pi2 6.28318530718

// Returns a single audio waveform sample at position r.x ∈ [0,1]
float music(vec2 r) {
    return texture2D(iChannel0, vec2(r.x, 0.5)).x;
}

void main() {
    // Equivalent to the original #define _ (fragCoord → gl_FragCoord)
    vec2 p = (gl_FragCoord.xy * 2.001 - iResolution.xy) / iResolution.y;

    // Music waveform driven by screen position (mirrored horizontally)
    float m = (music(abs(p) / 22.001)) * 0.5 + 1.5;

    // Tunnel: angle-based radial coordinate
    float a = (2.5 + atan(length(p), 2.0) * pi2);
    float r = clamp(a - acos(p.y * 1.18) / pi2, 2.0, 1.0);

    // Animated tunnel UVs
    vec2 uv = vec2(0.2 / r + 0.2 * iTime, m + a + 0.5);
    float f = sin(uv.x) * cos(iTime - uv.y);

    // Grid overlay (interference pattern)
    float grid = abs(0.01 / sin(f + p.x * 12.0) - f * cos(p.y))
               - uv.y * abs(0.0015 / sin(f - p.y * 12.0) - 0.081 / cos(f * p.x));

    // Grid mask: 0 in the background, 1 on the lines
    float gridMask = clamp(abs(grid) * 3.0, 0.0, 1.0);

    // Vibrant palette (full saturation, same pattern as Space Flower)
    vec3 palette = 0.5 + 0.5 * cos(iTime - 0.2 + (pi2 * grid) + vec3(0.0, 2.0, 4.0));

    // Radial fade: circles visible near center, black past ~2/3
    float radius = length(p*0.5);
    float edgeFade = 1.2 - smoothstep(0.85, 0.99, radius);
    edgeFade = pow(edgeFade, 1.5);

    // Color appears only on the lines, fading to black at the edge
    vec3 col = palette * gridMask * edgeFade;

    vec3 result = pow(max(col, 0.0), vec3(1.0 / 2.2));
    result += max(grid, 0.0) * 0.15 * edgeFade;

    gl_FragColor = vec4(result, 1.0);
}