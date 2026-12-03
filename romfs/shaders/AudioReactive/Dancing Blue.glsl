// Blue Waves with Dark Background - Audio Reactive
precision mediump float;
uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel0; // Waveform
varying vec2 vUV;

void main() {
    vec2 uv = vUV;
    vec3 col = vec3(0.0);

    // Smooth waveform: average 12 samples around each pixel
    float wave = 0.0;
    for (int i = 0; i < 12; i++) {
        float offset = (float(i) - 3.5) / 512.0;
        wave += texture2D(iChannel0, vec2(uv.x + offset, 0.2)).r;
    }
    wave /= 8.0;

    float wy = 0.5 + wave * 0.24;
    float dist = abs(uv.y - wy);

    // --- Glow stack: core + mid glow + wide halo ---
    // Sharp white-blue core (1-2 pixels)
    float core = smoothstep(0.006, 0.0, dist); //line thickness
    
    // Mid glow — bright blue, ~10 pixels radius
    float midGlow = smoothstep(0.03, 0.0, dist);
    midGlow = pow(midGlow, 2.0);
    
    // Wide halo — dimmer, ~30 pixels radius
    float halo = pow(smoothstep(0.20, 0.0, dist), 3.0);

    // Electric blue palette
    vec3 coreColor = vec3(0.9, 0.95, 1.0);   // white-blue (brightest)
    vec3 midColor  = vec3(0.1, 0.5, 1.0);    // electric blue
    vec3 haloColor = vec3(0.0, 0.2, 0.6);    // deep blue

    // Combine: additive, weighted by intensity
    col += coreColor * core * 1.5;
    col += midColor  * midGlow * 1.2;
    col += haloColor * halo * 0.8;

    gl_FragColor = vec4(col, 1.0);
}