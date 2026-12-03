// "Rocaille" by @XorDev
// Converted for ShaderFun (Nintendo Switch, GLSL ES 2.0)
// - Float loop counters → int
// - tanh() implemented for ES 2.0
// - vec4 int literals → float literals

precision highp float;

uniform vec3  iResolution;
uniform float iTime;

// tanh implementation for ES 2.0
vec4 tanh4(vec4 x) {
    vec4 e = exp(-2.0 * abs(x));
    return sign(x) * (1.0 - e) / (1.0 + e);
}

void main() {
    vec2 v = iResolution.xy;
    vec2 p = (gl_FragCoord.xy + gl_FragCoord.xy - v) / v.y / 0.3;

    vec4 O = vec4(0.0);

    for (int ii = 0; ii < 9; ii++) {
        float i = float(ii);
        
        // Add coloring, attenuated by resolution
        O += (cos(i + vec4(0.0, 1.0, 2.0, 3.0)) + 1.0) / 6.0 / length(v);
        
        // Turbulence loop — 9 iterations of domain warping
        v = p;
        for (int ff = 0; ff < 9; ff++) {
            float f = float(ff) + 1.0;
            v += sin(v.yx * f + i + iTime) / f;
        }
    }

    // Tanh tone-mapping
    O = tanh4(O * O);

    gl_FragColor = O;
}