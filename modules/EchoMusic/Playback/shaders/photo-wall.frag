// SPDX-License-Identifier: GPL-3.0-only
#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf
{
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 viewSize;
    float cornerRadius;
    vec2 cropScale;
    vec4 qt_SubRect_source;
};
layout(binding = 1) uniform sampler2D source;
void main()
{
    vec2 halfSize = viewSize * 0.5;
    float radius = clamp(cornerRadius, 0.0, min(halfSize.x, halfSize.y));
    vec2 q = abs(qt_TexCoord0 * viewSize - halfSize) - halfSize + radius;
    float distance = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
    // Derivatives keep a one-device-pixel boundary through DPR, item scaling
    // and circular avatars. The premultiplied source keeps its own alpha.
    float edge = max(length(vec2(dFdx(distance), dFdy(distance))), 0.0001);
    float coverage = clamp(0.5 - distance / edge, 0.0, 1.0);
    // The artwork is already drawn. Feather only the blurred bottom part,
    // reusing its atlas texture without an offscreen capture per delegate.
    float mask = smoothstep(0.536, 0.81, qt_TexCoord0.y);
    if (mask <= 0.0) {
        fragColor = vec4(0.0);
        return;
    }
    vec2 uv = (qt_TexCoord0 - 0.5) * cropScale / 1.06 + 0.5;
    vec2 inset = 0.5 / max(viewSize, vec2(1.0));
    vec4 color = vec4(0.0);
    for (int i = 0; i < 24; ++i) {
        float a = float(i) * 2.399963;
        vec2 offset = vec2(cos(a), sin(a)) * sqrt(float(i) / 24.0);
        vec2 tap = clamp(uv + offset * cropScale * 0.048, inset, 1.0 - inset);
        color += texture(source, qt_SubRect_source.xy + tap * qt_SubRect_source.zw);
    }
    fragColor = color * (qt_Opacity * coverage * mask / 24.0);
}
