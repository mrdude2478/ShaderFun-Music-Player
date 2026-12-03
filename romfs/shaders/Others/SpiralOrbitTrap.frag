// Spiral orbit-trap fractal
// Converted and optimized for ShaderFun (Nintendo Switch, GLSL ES 2.0)
// - Iterations 150 → 100
// - Supersampling 5× → 3×
// - exp() falloff replaced with polynomial

precision highp float;

uniform vec3  iResolution;
uniform float iTime;

#define rot(a) mat2(cos(a), sin(a), -sin(a), cos(a))

// Fast exponential falloff replacement
// approx exp(-200*x) for x in [0, ~0.03]
// exp(-200*0.01) ≈ 0.135, exp(-200*0.03) ≈ 0.0025
// Polynomial: (1 - 200*x)^2 for small x, clamped to 0
float fastExp(float x) {
    float t = max(0.0, 1.0 - 200.0 * x);
    return t * t;
}

vec3 render(vec2 p) {
    // Zoom + rotation wrapper
    float zoomPulse = smoothstep(-0.3, 0.5, abs(0.5 - fract(iTime * 0.01)));
    p *= rot(iTime * 0.1) * (0.0002 + 0.7 * zoomPulse * zoomPulse * zoomPulse);
    
    p.y -= 0.2266;
    p.x += 0.2082;
    
    vec2 ot = vec2(100.0);
    float m = 100.0;
    
    for (int i = 0; i < 30; i++) {
        vec2 cp = vec2(p.x, -p.y);
        p = p + cp / dot(p, p) - vec2(0.0, 0.25);
        p *= 0.1;
        p *= rot(1.5);
        
        // Animated orbit trap — the .15*fract() term shifts the trap each iteration
        ot = min(ot, abs(p) + 0.15 * fract(max(abs(p.x), abs(p.y)) * 0.25 + iTime * 0.1 + float(i) * 0.15));
        m = min(m, abs(p.y));
    }
    
    // Fast falloff (was exp(-200*x)*2)
    vec2 otFall = vec2(fastExp(ot.x), fastExp(ot.y)) * 2.0;
    float mFall = fastExp(m);
    
    return vec3(otFall.x, otFall.y * 0.5 + otFall.x * 0.3, otFall.y) + mFall * 0.2;
}

void main() {
    vec2 uv = (gl_FragCoord.xy - iResolution.xy * 0.5) / iResolution.y;
    
    // 3× supersampling: center + 2 diagonal offsets
    // (replaces the original 5-sample center + 4-cardinal)
    vec2 d = vec2(0.5, 0.5) / iResolution.xy;
    vec3 col = render(uv)
             + render(uv + d.xy)
             + render(uv - d.xy);
    
    gl_FragColor = vec4(col * 0.333, 1.0);
}