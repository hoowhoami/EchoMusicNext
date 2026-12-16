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
    vec2 d = vec2(5.0 * strength) / extent;
    vec4 c = texture(source, uv) * 4.0;
    c += (texture(source, uv + vec2(d.x, 0)) + texture(source, uv - vec2(d.x, 0)) +
          texture(source, uv + vec2(0, d.y)) + texture(source, uv - vec2(0, d.y))) *
         2.0;
    c += texture(source, uv + d) + texture(source, uv - d) + texture(source, uv + vec2(d.x, -d.y)) +
         texture(source, uv - vec2(d.x, -d.y));
    c *= 0.0625;
    float outside = smoothstep(feather, extent.y, y);
    // A translucent row drawn on top of itself would leave a hard seam at
    // the clip. Replace it inside, and draw only its continuation outside.
    c *= (1.0 - 0.58 * strength) * (1.0 - outside * (direction > 0.0 ? 1.0 : 0.5));
    if (y <= feather)
        c += texture(base, uv) * (1.0 - c.a);
    fragColor = c * (strength * qt_Opacity);
}
