// SPDX-License-Identifier: GPL-3.0-only
// Adapted from xiaotian2333/EchoMusic 34e23cf9, coverFrostedGlassRenderer.ts.
// Material reference: https://shader02.hkz404.com/lessons/wired-frosted-glass/
#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf
{
    mat4 qt_Matrix;
    float qt_Opacity;
};
vec2 hash22Periodic(vec2 p, float period)
{
    p = mod(p, period);
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.xx + p3.yz) * p3.zy);
}

float hash12Periodic(vec2 p, float period)
{
    p = mod(p, period);
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float valueNoisePeriodic(vec2 uv, float period)
{
    vec2 p = uv * period;
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);

    float a = hash12Periodic(i, period);
    float b = hash12Periodic(i + vec2(1.0, 0.0), period);
    float c = hash12Periodic(i + vec2(0.0, 1.0), period);
    float d = hash12Periodic(i + vec2(1.0, 1.0), period);
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

vec2 pebbleVoronoi(vec2 uv, float period, float smoothness)
{
    vec2 p = uv * period;
    vec2 n = floor(p);
    vec2 f = fract(p);

    float smoothDist = 8.0;
    float f1 = 8.0;
    float f2 = 8.0;

    for (int j = -1; j <= 1; j++) {
        for (int i = -1; i <= 1; i++) {
            vec2 g = vec2(float(i), float(j));
            vec2 o = hash22Periodic(n + g, period);
            vec2 r = g + (0.16 + 0.68 * o) - f;
            float d = length(r);

            float h = clamp(0.5 + 0.5 * (smoothDist - d) / smoothness, 0.0, 1.0);
            smoothDist = mix(smoothDist, d, h) - smoothness * h * (1.0 - h);

            if (d < f1) {
                f2 = f1;
                f1 = d;
            } else if (d < f2) {
                f2 = d;
            }
        }
    }

    float dome = cos(clamp(smoothDist * 1.52, 0.0, 1.0) * 1.5707963);
    dome = dome * dome;
    float ridge = smoothstep(0.0, 0.38, clamp(f2 - f1, 0.0, 1.0));
    return vec2(dome, ridge);
}

float glassHeight(vec2 uv)
{
    vec2 warp = vec2(valueNoisePeriodic(uv + vec2(0.17, 0.41), 10.0) - 0.5,
                     valueNoisePeriodic(uv + vec2(0.63, 0.29), 10.0) - 0.5) *
                0.016;
    vec2 wuv = uv + warp;

    float macro =
        valueNoisePeriodic(uv, 6.0) * 0.16 + valueNoisePeriodic(uv + vec2(0.31, 0.73), 12.0) * 0.11;

    vec2 p1 = pebbleVoronoi(wuv, 32.0, 0.25);
    float primaryPebble = p1.x * 0.52 + p1.y * 0.09;

    vec2 p2 = pebbleVoronoi(wuv + vec2(0.37, 0.19), 64.0, 0.28);
    float secondaryPebble = p2.x * 0.25;

    float fineRipple = valueNoisePeriodic(wuv + vec2(0.11, 0.83), 120.0) * 0.06;

    return macro + primaryPebble + secondaryPebble + fineRipple;
}

void main()
{
    vec2 vUv = qt_TexCoord0;
    float eps = 1.5 / 1024.0;
    float hC = glassHeight(vUv);
    float hL = glassHeight(vUv - vec2(eps, 0.0));
    float hR = glassHeight(vUv + vec2(eps, 0.0));
    float hD = glassHeight(vUv - vec2(0.0, eps));
    float hU = glassHeight(vUv + vec2(0.0, eps));

    float scale = 0.0195;
    vec2 grad = vec2(hL - hR, hD - hU) / (2.0 * eps) * scale;
    vec3 n = normalize(vec3(grad, 1.0));

    float lap = (hC * 4.0 - hL - hR - hD - hU) * 16.0;
    float curv = clamp(0.5 + lap * 0.45, 0.0, 1.0);

    fragColor = vec4(n.xy * 0.5 + 0.5, clamp(hC * 0.88, 0.0, 1.0), curv);
}
