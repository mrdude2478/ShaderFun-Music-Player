// Complex Spinner
// OPTIMISED for fast start-up: same look, about half the code for the GPU driver to compile.
// The primary ray and the reflection ray now share ONE march loop (the scene function used to be
// copied into two separate loops plus two normal calculations), and the colour lookups are one tiny function.

precision mediump float;

uniform vec3 iResolution;
uniform float iTime;
varying vec2 vUV;

#define PI 3.14159265
#define timeadd 25.0

vec2 ObjUnion(in vec2 obj0, in vec2 obj1) {
    if (obj0.x < obj1.x)
        return obj0;
    else
        return obj1;
}

vec2 rot(vec2 p, float r) {
    float s = sin(r); float c = cos(r);
    return p * mat2(c, -s, s, c);
}

vec2 rotsim(vec2 p, float s) {
    vec2 ret = rot(p, -PI / (s * 2.0));
    ret = rot(p, floor(atan(ret.x, ret.y) / PI * s) * (PI / s));
    return ret;
}

vec2 revolve(vec2 p) {
    p.x = length(p);
    return p;
}

//IQ signed box
float sdBox(vec3 p, vec3 b) {
    vec3 d = abs(p) - b;
    return min(max(d.x, max(d.y, d.z)), 0.0) + length(max(d, 0.0));
}

vec2 obj0(in vec3 p) {
    p.z = p.z - 3.5;
    float c1 = sdBox(p, vec3(0.25, 0.25, 0.25));
    float c2 = sdBox(p, vec3(1.5, 0.15, 0.15));
    float c3 = sdBox(p, vec3(0.15, 1.5, 0.15));
    return vec2(min(min(c1, c3), c2), 0.0);
}

vec2 obj1(vec3 p) {
    p.z = p.z - 6.0;
    float c1 = sdBox(p, vec3(1.5, 0.15, 0.3));
    float c2 = sdBox(p, vec3(0.15, 1.5, 0.3));
    return vec2(min(c1, c2), 1.0);
}

vec2 obj2(vec3 p) {
    float time = iTime + timeadd;
    vec3 op = p;
    p.xz = revolve(p.xz);
    p.x -= 32.0;
    op.xz = rot(op.xz, time * 0.3);
    p.xy = rot(p.xy, atan(op.z, op.x) * 24.0 * sin(time * 0.2));
    p.x -= sin(time * 2.0);
    return vec2(length(max(abs(p.xy) - vec2(0.5, 0.1), 0.0)) - 0.2, 2.0);
}

// colour of each object: blue cross, pink bars, orange reflective ring
vec3 matCol(float id) {
    vec3 c = vec3(1.0, 0.5, 0.2);
    if (id < 1.5) c = vec3(1.0, 0.7, 0.6);
    if (id < 0.5) c = vec3(0.2, 0.5, 1.0);
    return c;
}

vec2 inObj(in vec3 p) {
    vec3 b = p;
    p.xz = rotsim(p.xz, 64.0);
    p.z = p.z - 32.0;
    p.yz = rotsim(p.yz, 8.0);
    return ObjUnion(ObjUnion(obj0(p), obj1(p)), obj2(b));
}

// tetrahedron normal
vec3 objNormal(vec3 p) {
    const float n_er = 0.02;
    float v1 = inObj(vec3(p.x + n_er, p.y - n_er, p.z - n_er)).x;
    float v2 = inObj(vec3(p.x - n_er, p.y - n_er, p.z + n_er)).x;
    float v3 = inObj(vec3(p.x - n_er, p.y + n_er, p.z - n_er)).x;
    float v4 = inObj(vec3(p.x + n_er, p.y + n_er, p.z + n_er)).x;
    return normalize(vec3(v4 + v1 - v3 - v2, v3 + v4 - v1 - v2, v2 + v4 - v3 - v1));
}

void cameraSetup(out vec3 prp, out vec3 scp) {
    float time = iTime + timeadd;

    vec2 vPos = vUV * 2.0 - 1.0;
    vPos.x *= iResolution.x / iResolution.y;

    //Camera animation
    vec3 vuv = vec3(sin(time * 0.7), 1.0, sin(time * 0.9));
    float camSpeed = time * 0.3;
    vec3 vrp = vec3(sin(camSpeed + 0.2) * 32.0, 0.0, cos(camSpeed + 0.2) * 32.0);
    float camCenterDist = 2.1 + exp(-20.0 * pow(sin(time * 0.2) + 1.0, 20.0)) * 2.8;
    prp = vec3(sin(camSpeed) * 32.0, 0.0, cos(camSpeed) * 32.0);

    vec3 camX = normalize(prp);
    vec3 camY = vec3(0.0, 1.0, 0.0);
    vec3 camZ = normalize(vrp - prp);

    vec3 camMovP = vec3(sin(time) * camCenterDist, cos(time) * camCenterDist, 0.0);
    prp = prp + camMovP.x * camX + camMovP.y * camY + camMovP.z * camZ;
    float vpd = 1.5;

    //Camera setup
    vec3 vpn = normalize(vrp - prp);
    vec3 u = normalize(cross(vuv, vpn));
    vec3 v = cross(vpn, u);
    vec3 scrCoord = prp + vpn * vpd + vPos.x * u + vPos.y * v;
    scp = normalize(scrCoord - prp);
}

// One loop marches the camera ray; if it lands on the orange reflective ring the SAME loop carries on
// along the reflected ray, so the scene function and the normal only appear in the code once.
void raymarching(out vec4 fragColor, in vec3 prp, in vec3 scp) {
    vec3 ro = prp;
    vec3 rd = scp;
    float maxd = 48.0;
    float eps = 0.001;
    float f = 1.0;
    vec2 s = vec2(0.1, 0.0);
    bool second = false;
    vec3 objColor = vec3(0.0);
    float f0 = 0.0;
    vec3 res = vec3(0.0);

    for (int i = 0; i < 132; i++) {
        if (abs(s.x) < eps || f > maxd) {
            if (f >= maxd) {
                // missed: black sky, or the end of a reflection
                if (second) res = objColor * 0.8 * (1.0 - f0 * 0.03);
                break;
            }
            vec3 p = ro + rd * f;
            vec3 n = objNormal(p);
            float b = abs(dot(n, normalize(ro - p)));
            vec3 oc = b * matCol(s.y) + pow(b, 8.0);

            if (second) {
                res = (objColor * 0.8 + oc * 0.2) * (1.0 - f0 * 0.03);
                break;
            }
            if (s.y > 1.5) {
                // the reflective ring: remember its colour and carry on along the reflected ray
                objColor = oc;
                f0 = f;
                ro = p - 0.02 * rd;
                rd = reflect(rd, n);
                f = 0.0;
                s = vec2(0.1, 0.0);
                maxd = 16.0;
                eps = 0.01;
                second = true;
                continue;
            }
            res = oc * (1.0 - f * 0.03);
            break;
        }
        f += s.x;
        s = inObj(ro + rd * f);
    }
    fragColor = vec4(res, 1.0);
}

void main() {
    vec3 prp;
    vec3 scp;
    cameraSetup(prp, scp);

    vec4 fragColor;
    raymarching(fragColor, prp, scp);
    gl_FragColor = fragColor;
}
