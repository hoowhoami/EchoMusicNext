// SPDX-License-Identifier: GPL-3.0-only
#version 440
#extension GL_GOOGLE_include_directive : require
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf
{
    mat4 qt_Matrix;
    float qt_Opacity;
    vec4 shimmerColor;
    vec2 viewSize;
    float cornerRadius;
    float phase;
};
#include "skeleton-coverage.glsl"
void main()
{
    fragColor = skeletonCoverage(qt_TexCoord0, viewSize, cornerRadius);
}
