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
    vec2 cropScale;
    vec4 qt_SubRect_source;
};
layout(binding = 1) uniform sampler2D source;
vec3 srgbToLinear(vec3 c)
{
    vec3 lo = c / 12.92;
    vec3 hi = pow(max((c + 0.055) / 1.055, vec3(0.0)), vec3(2.4));
    return mix(lo, hi, step(vec3(0.04045), c));
}

void main()
{

    // Store scene and pyramid in the renderer's bottom-up UV convention.
    vec2 uv = (vec2(qt_TexCoord0.x, 1.0 - qt_TexCoord0.y) - 0.5) * cropScale + 0.5;
    vec4 sampleColor = texture(source, qt_SubRect_source.xy + uv * qt_SubRect_source.zw);
    vec3 rgb = sampleColor.a > 0.0 ? sampleColor.rgb / sampleColor.a : vec3(0.0);
    fragColor = vec4(srgbToLinear(rgb), 1.0);
}
