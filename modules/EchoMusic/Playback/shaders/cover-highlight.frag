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
    float uAspect;
    vec2 uResolution;
    vec2 tilt;
    float uFrost;
    float uBumpStrength;
    float uPebbleScale;
    float uRefract;
    float uGlare;
};
layout(binding = 1) uniform sampler2D tScene;
layout(binding = 2) uniform sampler2D tBlur1;
layout(binding = 3) uniform sampler2D tBlur2;
layout(binding = 4) uniform sampler2D tBlur3;
layout(binding = 5) uniform sampler2D tBlur4;
layout(binding = 6) uniform sampler2D tGlassNormal;
const float PI = 3.14159265359;
const float GOLDEN_ANGLE = 2.39996322973;

vec3 RRTAndODTFit(vec3 v)
{
    vec3 a = v * (v + 0.0245786) - 0.000090537;
    vec3 b = v * (0.983729 * v + 0.4329510) + 0.238081;
    return a / b;
}

vec3 ACESFilmic(vec3 color, float exposure)
{
    const mat3 ACESInputMat = mat3(vec3(0.59719, 0.07600, 0.02840), vec3(0.35458, 0.90834, 0.13383),
                                   vec3(0.04823, 0.01566, 0.83777));
    const mat3 ACESOutputMat =
        mat3(vec3(1.60475, -0.10208, -0.00327), vec3(-0.53108, 1.10813, -0.07276),
             vec3(-0.07367, -0.00605, 1.07602));
    color *= exposure / 0.6;
    color = ACESInputMat * color;
    color = RRTAndODTFit(color);
    color = ACESOutputMat * color;
    return clamp(color, 0.0, 1.0);
}

vec3 linearToSRGB(vec3 c)
{
    vec3 lo = c * 12.92;
    vec3 hi = 1.055 * pow(max(c, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055;
    return mix(lo, hi, step(vec3(0.0031308), c));
}

vec3 srgbToLinear(vec3 c)
{
    vec3 lo = c / 12.92;
    vec3 hi = pow(max((c + 0.055) / 1.055, vec3(0.0)), vec3(2.4));
    return mix(lo, hi, step(vec3(0.04045), c));
}

float hash12(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float D_GGX(float ndh, float roughness)
{
    float a = roughness * roughness;
    float a2 = a * a;
    float d = ndh * ndh * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d + 1e-5);
}

float G_SchlickGGX(float ndv, float roughness)
{
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return ndv / (ndv * (1.0 - k) + k + 1e-5);
}

float F_Schlick(float cosTheta, float f0)
{
    return f0 + (1.0 - f0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 samplePyramid(vec2 uv, float blurLevel)
{
    vec2 cUv = clamp(uv, vec2(0.003), vec2(0.997));
    float b = clamp(blurLevel, 0.0, 1.0) * 4.0;
    if (b < 1.0)
        return mix(texture(tScene, cUv).rgb, texture(tBlur1, cUv).rgb, smoothstep(0.0, 1.0, b));
    if (b < 2.0)
        return mix(texture(tBlur1, cUv).rgb, texture(tBlur2, cUv).rgb,
                   smoothstep(0.0, 1.0, b - 1.0));
    if (b < 3.0)
        return mix(texture(tBlur2, cUv).rgb, texture(tBlur3, cUv).rgb,
                   smoothstep(0.0, 1.0, b - 2.0));
    return mix(texture(tBlur3, cUv).rgb, texture(tBlur4, cUv).rgb, smoothstep(0.0, 1.0, b - 3.0));
}

void main()
{
    vec2 vUv = vec2(qt_TexCoord0.x, 1.0 - qt_TexCoord0.y);
    // The actual Rx(-y) Ry(x) pose expressed in the upward Y basis. Only
    // lighting uses the amplified tilt, never the cover geometry.
    vec2 angles = clamp(tilt * 1.9, vec2(-1.15), vec2(1.15));
    float sa = sin(angles.y), ca = cos(angles.y);
    float sb = sin(angles.x), cb = cos(angles.x);
    vec3 uTangent = vec3(cb, -sa * sb, -ca * sb);
    vec3 uBitangent = vec3(0.0, ca, -sa);
    vec3 uNormal = cross(uTangent, uBitangent);

    vec2 screenUv = vUv;
    float planeHeight = 1.90;
    vec2 vPlanePos = vec2((vUv.x - 0.5) * planeHeight * uAspect, (vUv.y - 0.5) * planeHeight);
    vec3 T = normalize(uTangent);
    vec3 B = normalize(uBitangent);
    vec3 Np = normalize(uNormal);
    vec3 vWorldPos = T * vPlanePos.x + B * vPlanePos.y;

    vec2 glassCoord = vPlanePos * 0.52;
    float baseTile = 3.0 * uPebbleScale;
    vec2 pUv1 = glassCoord * baseTile;
    mat2 rot37 = mat2(0.8, -0.6, 0.6, 0.8);
    mat2 rot37T = mat2(0.8, 0.6, -0.6, 0.8);
    vec2 pUv2 = (rot37 * glassCoord) * (baseTile * 1.63) + vec2(0.37, 0.71);

    vec4 tex1 = texture(tGlassNormal, pUv1);
    vec4 tex2 = texture(tGlassNormal, pUv2);

    vec2 n1 = tex1.xy * 2.0 - 1.0;
    vec2 n2 = rot37T * (tex2.xy * 2.0 - 1.0);

    vec2 combinedN = (n1 * 0.78 + n2 * 0.42) * uBumpStrength;
    vec2 refractN = (n1 * 0.88 + n2 * 0.34) * uBumpStrength;

    float pebbleHeight = tex1.b * 0.65 + tex2.b * 0.35;
    float pebbleCurv = (tex1.a - 0.5) * 0.72 + (tex2.a - 0.5) * 0.38;

    vec3 nLocal = normalize(vec3(combinedN * 1.28, 1.0));
    vec3 N_world = normalize(T * nLocal.x + B * nLocal.y + Np * nLocal.z);

    vec2 refractBase = refractN * uRefract * vec2(1.0 / uAspect, 1.0);

    // 不做背景深度计算：磨砂程度直接取统一档位 uFrost。
    float effectiveFrost = clamp(uFrost, 0.0, 1.0);

    vec2 refractOffset = refractBase * (0.72 + 0.62 * effectiveFrost);
    float chromaSpread = 0.055;
    vec2 uvR = screenUv + refractOffset * (1.0 + chromaSpread);
    vec2 uvG = screenUv + refractOffset;
    vec2 uvB = screenUv + refractOffset * (1.0 - chromaSpread);

    float diskRadius =
        (0.0010 + 0.0115 * effectiveFrost) * (0.45 + 0.55 * min(1.0, effectiveFrost * 4.0));
    float rotJitter = hash12(floor(vUv * uResolution) + 0.5) * 6.2831853;

    vec3 transAcc = vec3(0.0);
    for (int i = 0; i < 8; i++) {
        float fi = float(i) + 0.5;
        float r = sqrt(fi / 8.0) * diskRadius;
        float ang = fi * GOLDEN_ANGLE + rotJitter;
        vec2 off = vec2(cos(ang), sin(ang)) * r * vec2(1.0 / uAspect, 1.0);
        vec3 s;
        s.r = samplePyramid(uvR + off, effectiveFrost).r;
        s.g = samplePyramid(uvG + off, effectiveFrost).g;
        s.b = samplePyramid(uvB + off, effectiveFrost).b;
        transAcc += s;
    }
    // The embossed normals can displace the scene by several display pixels.
    // Preserve local detail where refraction crosses an edge, while keeping
    // the original transmission on smooth areas and the full normal for light.
    vec3 refracted = transAcc * 0.125;
    vec3 center = texture(tScene, screenUv).rgb;
    vec3 local = texture(tBlur1, screenUv).rgb;
    vec3 difference = max(abs(center - refracted), abs(center - local));
    float contrast = max(difference.r, max(difference.g, difference.b));
    float preserve = smoothstep(0.012, 0.12, contrast) * (1.0 - effectiveFrost);
    vec3 detail = mix(refracted, center, 0.88 * preserve);

    // Redistribute light without changing the level of a uniform patch.
    vec3 wideScatter = texture(tBlur4, clamp(uvG, vec2(0.003), vec2(0.997))).rgb;
    // Limit bleed across saturated patches to two 8-bit levels per channel.
    vec3 scatter = (wideScatter - detail) * 0.075 * (1.0 - preserve);
    vec3 transmitted = srgbToLinear(detail + clamp(scatter, vec3(-2.0 / 255.0), vec3(2.0 / 255.0)));

    float pebbleReliefAmt = uBumpStrength;
    float slopeMag = length(combinedN);
    float slopeTrans = 1.0 - clamp(slopeMag * 0.24 * pebbleReliefAmt, 0.0, 0.24);
    float lensCaustic =
        1.0 + pebbleCurv * 0.28 * pebbleReliefAmt + (pebbleHeight - 0.5) * 0.14 * pebbleReliefAmt;
    float backRefractBevel = 1.0 + dot(refractN, vec2(-0.55, 0.55)) * 0.16 * pebbleReliefAmt;
    transmitted *= clamp(slopeTrans * lensCaustic * backRefractBevel, 0.68, 1.38);

    // 固定世界空间光源与相机（与课程一致）。
    vec3 V = normalize(vec3(0.0, 0.0, 2.35) - vWorldPos);
    vec3 L = normalize(vec3(-0.92, 0.96, 3.15) - vWorldPos);
    vec3 H = normalize(L + V);

    float planeAlign = max(dot(Np, H), 0.0);
    float litMask = smoothstep(0.84, 0.992, planeAlign);

    // 双瓣 GGX 微表面高光。
    float ndv = max(dot(N_world, V), 0.001);
    float ndl = max(dot(N_world, L), 0.0);
    float ndh = max(dot(N_world, H), 0.0);
    float vdh = max(dot(V, H), 0.0);
    float fresnel = F_Schlick(vdh, 0.045);

    float broadRough = 0.245;
    float D_broad = D_GGX(ndh, broadRough);
    float G_broad = G_SchlickGGX(ndv, broadRough) * G_SchlickGGX(ndl, broadRough);
    float specBroad = (D_broad * G_broad) / (4.0 * ndv * ndl + 0.08) * ndl;

    float crispRough = 0.132;
    float D_crisp = D_GGX(ndh, crispRough);
    float G_crisp = G_SchlickGGX(ndv, crispRough) * G_SchlickGGX(ndl, crispRough);
    float specCrisp = (D_crisp * G_crisp) / (4.0 * ndv * ndl + 0.06) * ndl;

    float grazingEdge = pow(clamp(1.0 - max(dot(N_world, V), 0.0), 0.0, 1.0), 3.6);
    vec3 rimGlint = vec3(0.042, 0.068, 0.050) * grazingEdge * uBumpStrength;

    vec3 glareTint = vec3(0.96, 0.99, 0.95);
    vec3 specular = glareTint * uGlare *
                        (specBroad * (0.14 + 0.96 * litMask) * (0.55 + 3.2 * fresnel) +
                         specCrisp * (0.04 + 0.34 * litMask) * (0.85 + 4.2 * fresnel)) +
                    rimGlint;

    float coreVeil = pow(litMask, 2.6) * uGlare * (0.035 + 0.045 * uFrost);
    // The artwork is already display-referred. Only the additional reflected
    // light needs tone mapping. Leave the base free of film grading and tint.
    vec3 reflection = specular + vec3(0.84, 0.90, 0.84) * coreVeil;
    float vig = 1.0 - smoothstep(0.36, 1.42, length(screenUv - 0.5));
    vec3 light = ACESFilmic(reflection, 1.08) * mix(0.84, 1.0, vig);
    vec3 finalColor = transmitted + (1.0 - transmitted) * light;
    fragColor = vec4(linearToSRGB(finalColor), 1.0);
}
