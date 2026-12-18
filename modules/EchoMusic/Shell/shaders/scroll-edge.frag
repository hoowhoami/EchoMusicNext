// SPDX-License-Identifier: GPL-3.0-only
#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf
{
    mat4 qt_Matrix;
    float qt_Opacity;
    float leading;
};
layout(binding = 1) uniform sampler2D source;

void main()
{
    // Only fade the exposed gaps. The lenses read the original texture.
    vec2 uv = qt_TexCoord0;
    float fade = leading > 0.0 ? smoothstep(.34, 1.0, uv.y) : 1.0 - .35 * smoothstep(.0, 1.0, uv.y);
    fragColor = texture(source, uv) * (fade * qt_Opacity);
}
