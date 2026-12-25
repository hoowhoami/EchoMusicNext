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
    vec2 uTexelSize;
    float uRadius;
};
layout(binding = 1) uniform sampler2D tInput;
void main()
{
    vec2 vUv = qt_TexCoord0;
    vec2 d = uTexelSize * uRadius;
    vec4 c = texture(tInput, vUv) * 0.20;
    c += texture(tInput, vUv + vec2(d.x, 0.0)) * 0.115;
    c += texture(tInput, vUv + vec2(-d.x, 0.0)) * 0.115;
    c += texture(tInput, vUv + vec2(0.0, d.y)) * 0.115;
    c += texture(tInput, vUv + vec2(0.0, -d.y)) * 0.115;
    c += texture(tInput, vUv + vec2(d.x, d.y) * 0.92) * 0.085;
    c += texture(tInput, vUv + vec2(-d.x, d.y) * 0.92) * 0.085;
    c += texture(tInput, vUv + vec2(d.x, -d.y) * 0.92) * 0.085;
    c += texture(tInput, vUv + vec2(-d.x, -d.y) * 0.92) * 0.085;
    fragColor = vec4(c.rgb, 1.0);
}
