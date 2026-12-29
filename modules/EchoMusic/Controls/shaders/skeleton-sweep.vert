// SPDX-License-Identifier: GPL-3.0-only
#version 440
layout(location = 0) in vec2 position;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec3 shape;
layout(location = 0) out vec2 coords;
layout(location = 1) out vec3 dimensions;
layout(std140, binding = 0) uniform buf
{
    mat4 qt_Matrix;
    float qt_Opacity;
    float phase;
    vec4 shimmerColor;
};
void main()
{
    coords = uv;
    dimensions = shape;
    gl_Position = qt_Matrix * vec4(position, 0.0, 1.0);
}
