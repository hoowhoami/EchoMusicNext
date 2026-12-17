#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf
{
    mat4 qt_Matrix;
    float qt_Opacity;
    float strength;
    float angle;
    vec2 tilt;
    vec2 cropScale;
    vec4 qt_SubRect_source;
};
layout(binding = 1) uniform sampler2D source;

void main()
{
    vec2 uv = (qt_TexCoord0 - 0.5) * cropScale + 0.5;
    vec4 base = texture(source, qt_SubRect_source.xy + uv * qt_SubRect_source.zw);
    // Invert the source's 190% highlight plane, then screen three soft lobes
    // into the premultiplied image. Transparent rounded corners stay transparent.
    vec2 p = (qt_TexCoord0 - 0.5) / 1.9 + tilt * 0.18;
    float c = cos(angle), s = sin(angle);
    p = mat2(c, -s, s, c) * p / vec2(1.0 + strength * 0.22, 1.0 - strength * 0.12);
    float a = length(p / vec2(0.32, 0.20));
    float b = length((p + vec2(0.10, 0.08)) / vec2(0.34, 0.24));
    float d = length((p - vec2(0.12, 0.08)) / vec2(0.30, 0.22));
    vec4 white =
        mix(vec4(1, 1, 1, 0.65), vec4(245.0 / 255.0, 250.0 / 255.0, 1, 0.32), min(a / 0.30, 1.0));
    white =
        mix(white, vec4(215.0 / 255.0, 235.0 / 255.0, 1, 0.10), clamp((a - 0.30) / 0.28, 0.0, 1.0));
    white.a *= clamp((0.82 - a) / 0.24, 0.0, 1.0);
    vec4 blue = mix(vec4(145.0 / 255.0, 210.0 / 255.0, 1, 0.22),
                    vec4(185.0 / 255.0, 225.0 / 255.0, 1, 0.08), min(b / 0.42, 1.0));
    blue.a *= clamp((0.78 - b) / 0.36, 0.0, 1.0);
    vec4 pink = mix(vec4(1, 200.0 / 255.0, 225.0 / 255.0, 0.18),
                    vec4(1, 225.0 / 255.0, 240.0 / 255.0, 0.06), min(d / 0.45, 1.0));
    pink.a *= clamp((0.80 - d) / 0.35, 0.0, 1.0);
    vec3 light = mix(mix(pink.rgb * pink.a, blue.rgb, blue.a), white.rgb, white.a);
    fragColor = vec4(base.rgb + (base.a - base.rgb) * light * strength * 0.6, base.a) * qt_Opacity;
}
