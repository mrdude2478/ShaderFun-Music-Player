// Spinning slash / razor vortex with spectrum spikes
precision mediump float;
//!scroller off
//audio off

uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel1;
uniform sampler2D iChannel0; // Waveform
varying vec2 vUV;

float getWaveform() {
    // Current waveform amplitude
    return texture2D(iChannel0, vec2(0.5, 0.0)).r;
}

float getTreble() {
    // High frequencies - 50% to 100% of spectrum
    float treble = 0.0;
    for(int i = 25; i < 50; i++) {
        treble += texture2D(iChannel1, vec2(float(i) / 50.0, 0.0)).r;
    }
    return treble / 25.0;
}

float getMid() {
    // Mid frequencies - 10% to 50% of spectrum
    float mid = 0.0;
    for(int i = 5; i < 25; i++) {
        mid += texture2D(iChannel1, vec2(float(i) / 50.0, 0.0)).r;
    }
    return mid / 20.0;
}

float getBass() {
    // Low frequencies (bass) - first 10% of spectrum
    float bass = 0.0;
    for(int i = 0; i < 5; i++) {
        bass += texture2D(iChannel1, vec2(float(i) / 50.0, 0.0)).r;
    }
    return bass / 5.0;
}

void main() {
    vec2 uv = (vUV - 0.5) * 2.0;
    uv.x *= iResolution.x / iResolution.y;
    float t = iTime;
    float waveform = getWaveform();
    float treble = getTreble();
    float mid = getMid();
    float xxx = getBass();
    

    float r = length(uv);
    float a = atan(uv.y, uv.x);

    float bass = 0.0, high = 0.0;
    for (int i = 0; i < 5; i++) {
        bass += texture2D(iChannel1, vec2(float(i) / 64.0, 0.0)).r;
        high += texture2D(iChannel1, vec2(0.5 + float(i) / 64.0, 0.0)).r;
    }
    bass *= 0.2;
    high *= 0.2;

    // rotating polar warp
    float spin = t * (1.2) + a;
    vec2 p = vec2(cos(spin), sin(spin)) * r;
    p += 0.15 * vec2(sin(p.y * 8.0 + t * 3.0), cos(p.x * 8.0 - t * 2.0));

    // slash blades
    float blades = 0.3;
    for (int i = 0; i < 4; i++) {
        float fi = float(i);
        float ang = a * (3.0 + fi) + t * (0.5 + (fi*3.14) * 0.4) - 1.0 * 3.0;
        float slash = abs(sin(ang));
        slash = pow(slash, 12.0 + high *20.0);
        float fade = exp(-r * (0.6 + fi * 0.6));
        blades += slash * fade;
    }

    vec3 col = vec3(0.01, 0.0, 0.03);
    col += vec3(0.3, 0.8, 1.0) * treble * 0.9;
    col += vec3(1.0, 0.2, 0.5) * waveform * bass * 0.6;
    col += vec3(bass+0.1, bass - 0.5, waveform) * pow(blades, 1.6) * (0.4 + high + xxx);

    // core
    col += vec3(0.6, 0.9, 1.0) * exp(-r * (4.0 - mid * 2.0)) * (0.3 + treble);
    
    // === NEW: electric blue opposite-spin blades on loud bass ===
    // Only active when xxx (bass) crosses a threshold
    float blueActivate = smoothstep(0.35, 0.75, xxx);
    
    float blueBlades = 0.0;
    for (int i = 0; i < 3; i++) {
        float fi = float(i);
        // OPPOSITE SPIN: negative a, negative t
        float ang = -a * (3.0 + fi) - t * (0.8 + fi * 0.4);
        float slash = abs(sin(ang-treble));
        slash = pow(slash, xxx*2.0 + high * 15.0);
        float fade = exp(-r * (0.8 + fi * 0.5));
        blueBlades += slash * fade;
    }
    
    // Electric blue: strong blue, slight cyan, no red. Only ADDED, doesn't replace.
    col += vec3(0.0, 0.6, 1.0) * blueBlades * blueActivate * 0.8;
    // Bright cyan-white hot core
    col += vec3(0.4, 0.9, 1.0) * pow(blueBlades, 3.0) * blueActivate * 0.5;

    col = col / (1.0 + col * 0.5);
    gl_FragColor = vec4(col, 1.0);
}
