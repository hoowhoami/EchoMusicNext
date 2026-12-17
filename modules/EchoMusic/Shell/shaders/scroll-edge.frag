// SPDX-License-Identifier: GPL-3.0-only
#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf
{
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 extent;
    float direction;
    float feather;
};
layout(binding = 1) uniform sampler2D source;
layout(binding = 2) uniform sampler2D base;

void main()
{
    vec2 uv = qt_TexCoord0;
    // Distance into the visible page. Outside the clip only the blurred
    // continuation remains. Never draw a solid strip across empty space.
    float y = (direction > 0.0 ? 1.0 - uv.y : uv.y) * extent.y;
    float strength = smoothstep(0.0, feather, y);
    // Interpolate between successively smaller, prefiltered images. This
    // removes glyph detail before it reaches the lens without double images
    // from widely spaced taps. The clear side still shows the actual list.
    float under = smoothstep(feather, extent.y, y);
    float lod = strength * (1.6 + 0.9 * under);
    vec4 c = textureLod(source, uv, lod);
    // Reduce contrast continuously at the seam. Keep the window artwork
    // under the glass and only carry the colour of passing content across.
    c *= mix(1.0, 0.32, strength) * mix(1.0, 0.36, under);
    if (y <= feather)
        c += texture(base, uv) * (1.0 - c.a);
    fragColor = c * (strength * qt_Opacity);
}
