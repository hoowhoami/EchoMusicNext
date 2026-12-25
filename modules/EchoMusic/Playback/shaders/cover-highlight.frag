#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf
{
    mat4 qt_Matrix;
    float qt_Opacity;
    float strength;
    vec2 tilt;
    vec4 qt_SubRect_source;
};
layout(binding = 1) uniform sampler2D source;

// Smooth the slopes of neighbouring glass beads, keeping the relief fixed
// to the artwork as the light travels across it.
vec2 relief(vec2 p)
{
    vec2 cell = floor(p);
    vec2 sum = vec2(0.0);
    float weight = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 id = cell + vec2(x, y);
            vec3 h = fract(id.xyx * vec3(0.1031, 0.1030, 0.0973));
            h += dot(h, h.yzx + 33.33);
            vec2 jitter = fract((h.xx + h.yz) * h.zy);
            vec2 delta = p - id - (0.22 + jitter * 0.56);
            float w = max(0.0, 1.0 - dot(delta, delta));
            w *= w;
            sum += delta * (w * w);
            weight += w * w;
        }
    }
    return sum * (1.8 / max(weight, 0.001));
}

vec4 artwork(vec2 uv)
{
    return texture(source, qt_SubRect_source.xy + clamp(uv, 0.0, 1.0) * qt_SubRect_source.zw);
}

float lobe(float cosine, float roughness)
{
    float a = roughness * roughness;
    float d = 1.0 + (a - 1.0) * cosine * cosine;
    return a * a / (d * d);
}

void main()
{
    vec2 uv = qt_TexCoord0;
    vec4 base = artwork(uv);
    mat2 rotation = mat2(0.8, 0.6, -0.6, 0.8);
    vec2 grain =
        relief(uv * 56.0) * 0.78 + mat2(0.8, -0.6, 0.6, 0.8) * relief(rotation * uv * 113.0) * 0.42;
    vec2 slope = grain * 0.12;
    vec2 offset = slope * 0.08 * strength;
    vec4 red = artwork(uv + offset * 1.12);
    vec4 green = artwork(uv + offset);
    vec4 blue = artwork(uv + offset * 0.88);
    // Do not refract transparent pixels into the antialiased rounded edge.
    vec3 transmitted =
        mix(base.rgb, vec3(red.r, green.g, blue.b), min(red.a, min(green.a, blue.a)) * base.a);
    vec3 view = normalize(vec3((0.5 - uv) * 1.9, 2.35));
    vec3 light = normalize(vec3(-0.24, -0.28, 1.0));
    vec3 normal = normalize(vec3(slope + tilt * 1.9, 1.0));
    float nh = max(0.0, dot(normal, normalize(view + light)));
    float glare = 0.08 * (1.55 * lobe(nh, 0.34) + 2.35 * lobe(nh, 0.085));
    vec3 sheen = vec3(0.92, 0.97, 1.0) * glare + dot(slope, light.xy) * 0.65;
    vec3 rgb = transmitted + (base.a - transmitted) * sheen * strength;
    fragColor = vec4(clamp(rgb, vec3(0.0), vec3(base.a)), base.a) * qt_Opacity;
}
