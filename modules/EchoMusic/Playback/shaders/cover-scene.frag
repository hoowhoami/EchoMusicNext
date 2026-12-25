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
void main()
{

    // Store scene and pyramid in the renderer's bottom-up UV convention.
    vec2 uv = (vec2(qt_TexCoord0.x, 1.0 - qt_TexCoord0.y) - 0.5) * cropScale + 0.5;
    vec4 sampleColor = texture(source, qt_SubRect_source.xy + uv * qt_SubRect_source.zw);
    vec3 rgb = sampleColor.a > 0.0 ? sampleColor.rgb / sampleColor.a : vec3(0.0);
    // Keep the RGBA8 pyramid in display space to retain shadow precision.
    // The composite decodes the transmitted color once, before lighting.
    fragColor = vec4(rgb, 1.0);
}
