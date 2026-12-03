// Audio Reactive Gold and Blue Ribbons
precision mediump float;
uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel0;
uniform sampler2D iChannel1;
varying vec2 vUV;

const float overallSpeed = 0.65;
const float gridSmoothWidth = 0.015;
const float scale = 5.0;
const vec4 blueColor = vec4(0.25, 0.5, 1.0, 1.0);
const vec4 goldColor = vec4(1.0, 0.84, 0.0, 1.0);
const float minLineWidth = 0.08;
const float maxLineWidth = 0.8;
const float lineSpeed = 1.6 * overallSpeed;
const float lineAmplitude = 0.2;
const float lineFrequency = 0.2;
const float warpSpeed = 0.2 * overallSpeed;
const float warpFrequency = 0.5;
const float warpAmplitude = 0.5;
const float offsetFrequency = 0.5;
const float offsetSpeed = 1.33 * overallSpeed;
const float minOffsetSpread = 0.6;
const float maxOffsetSpread = 2.0;

#define drawCircle(pos, radius, coord) smoothstep(radius + gridSmoothWidth, radius, length(coord - (pos)))
#define drawSmoothLine(pos, halfWidth, t) smoothstep(halfWidth, 0.0, abs(pos - (t)))
#define drawCrispLine(pos, halfWidth, t) smoothstep(halfWidth + gridSmoothWidth, halfWidth, abs(pos - (t)))

float random(float t) {
    return (cos(t) + cos(t * 1.3 + 1.3) + cos(t * 1.4 + 1.4)) / 3.0;
}

float getBass() {
    float bass = 0.0;
    for (int i = 0; i < 5; i++) {
        bass += texture2D(iChannel1, vec2(float(i) / 50.0, 0.0)).r;
    }
    return bass / 5.0;
}

float getMid() {
    float mid = 0.0;
    for (int i = 5; i < 25; i++) {
        mid += texture2D(iChannel1, vec2(float(i) / 50.0, 0.0)).r;
    }
    return mid / 20.0;
}

float getTreble() {
    float treble = 0.0;
    for (int i = 25; i < 50; i++) {
        treble += texture2D(iChannel1, vec2(float(i) / 50.0, 0.0)).r;
    }
    return treble / 25.0;
}

float getWaveform() {
    return texture2D(iChannel0, vec2(0.5, 0.0)).r;
}

float getPlasmaY(float x, float horizontalFade, float offset, float audioInfluence) {
    float base = random(x * lineFrequency + iTime * lineSpeed) * horizontalFade * lineAmplitude;
    float audioMove = sin(x * 3.0 + iTime * 4.0) * audioInfluence * 2.0;
    return base + offset + audioMove;
}

void main() {
    vec2 fragCoord = vUV * iResolution.xy;
    vec2 uv = vUV;
    vec2 space = (fragCoord - iResolution.xy / 2.0) / iResolution.x * 2.0 * scale;

    float bass = getBass();
    float mid = getMid();
    float treble = getTreble();
    float waveform = getWaveform();

    float horizontalFade = 1.0 - (cos(uv.x * 6.28) * 0.5 + 0.5);

    float audioWarp = bass * 0.2;
    space.y += random(space.x * warpFrequency + iTime * warpSpeed) * (warpAmplitude + audioWarp) * (0.5 + horizontalFade);
    space.x += random(space.y * warpFrequency + iTime * warpSpeed + 2.0) * (warpAmplitude + mid) * horizontalFade;

    vec4 lines = vec4(0.0);

    float offsetTime = iTime * offsetSpeed;
    float offsetPosition = 0.0 + space.x * offsetFrequency;
    float rand = random(offsetPosition + offsetTime) * 0.5 + 0.5;

    float widthMod = 1.0 + treble * 3.0;
    float halfWidth = mix(minLineWidth, maxLineWidth * widthMod, rand * horizontalFade) / 2.0;

    float audioOffset = bass * 1.5 * sin(0.5 + iTime * 2.0);
    float offset = random(offsetPosition + offsetTime) * mix(minOffsetSpread, maxOffsetSpread * (1.0 + mid * 2.0), horizontalFade) + audioOffset;

    float linePosition = getPlasmaY(space.x, horizontalFade, offset, waveform);

    float lineBrightness = 1.0 + treble * 2.0;
    float line = (drawSmoothLine(linePosition, halfWidth, space.y) / 2.0 +
                 drawCrispLine(linePosition, halfWidth * 0.15, space.y)) * lineBrightness;

    float circleX = mod(0.0 + iTime * (lineSpeed + bass * 0.5), 25.0) - 12.0;
    vec2 circlePosition = vec2(circleX, getPlasmaY(circleX, horizontalFade, offset, waveform));
    float circleSize = 0.01 * (1.0 + mid * 0.5);
    float circle = drawCircle(circlePosition, circleSize, space) * 4.0 * (1.0 + waveform * 2.0);

    line = line + circle;

    vec4 currentColor;
    if (mod(bass * 10.0, 2.0) < 1.0) {
        currentColor = blueColor;
    } else {
        currentColor = goldColor;
    }

    currentColor *= (1.0 + mid * 0.5);
    lines += line * currentColor * rand * (1.0 + waveform);

    gl_FragColor = lines;
}