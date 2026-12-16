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
    float thickness;
    float refraction;
    float dispersion;
    float blur;
    float highlight;
    vec4 tint;
    vec2 light;
    vec4 textureRect;
    float hasTexture;
    float fixedLight;
    float lightFace;
};
layout(binding = 1) uniform sampler2D source;

vec4 sampleGlass(vec2 uv, vec2 split)
{
    uv = textureRect.xy + uv * textureRect.zw;
    split *= textureRect.zw;
    vec4 c = texture(source, uv);
    if (dot(split, split) > 0.0) {
        vec4 red = texture(source, uv - split);
        vec4 blue = texture(source, uv + split);
        c.r = min(red.r, c.a);
        c.b = min(blue.b, c.a);
    }
    // Small, bounded aperture on the local background texture.
    if (blur > 0.0) {
        vec2 a = vec2(0.25, 0.0) * textureRect.zw * blur / viewSize;
        vec2 b = vec2(0.0, 0.25) * textureRect.zw * blur / viewSize;
        c = (4.0 * c + texture(source, uv + a) + texture(source, uv - a) + texture(source, uv + b) +
             texture(source, uv - b)) *
            0.125;
    }
    return c;
}

void main()
{
    vec2 halfSize = viewSize * 0.5;
    vec2 p = (qt_TexCoord0 - 0.5) * viewSize;
    vec2 q = abs(p) - halfSize + cornerRadius;
    vec2 arc = max(q, 0.0);
    float r = length(arc);
    float depth = cornerRadius - r - min(max(q.x, q.y), 0.0);
    float edge = max(length(vec2(dFdx(depth), dFdy(depth))), 0.0001);
    float coverage = clamp(0.5 + depth / edge, 0.0, 1.0);
    // Keep the exact silhouette, but widen the bend inside tight corners.
    // A nearest-edge normal would abruptly switch axes along each diagonal.
    float bendRadius = max(cornerRadius, max(0.5, 1.6 * depth));
    vec2 bend = max(abs(p) - halfSize + min(bendRadius, min(halfSize.x, halfSize.y)), 0.0);
    vec2 normal = sign(p) * bend / max(length(bend), 0.0001);
    float limit = min(halfSize.x, halfSize.y);
    // A curved cross section displaces samples across the body, with a
    // much steeper slope at the meniscus. Pressure changes the focal length.
    float band = max(0.001, min(limit, thickness * 2.6));
    float t = clamp(1.0 - depth / band, 0.0, 1.0);
    float slope = t * (0.38 + 0.92 * t * t);
    float focus = min(thickness * refraction, 0.54 * limit);
    vec2 direction = light / max(length(light), 0.05);
    // Tangential magnification bends a straight line crossing a long pill,
    // including away from the two round ends.
    vec2 local = p / halfSize;
    vec2 tangent = local * (1.0 - local * local) * (1.0 - abs(normal));
    vec2 offset = (normal * slope + tangent * (0.18 + 1.45 * t * t) + light * 0.18 * (1.0 - t)) *
                  focus / viewSize;
    vec4 c = hasTexture > 0.5 ? sampleGlass(qt_TexCoord0 - offset, offset * dispersion * 0.65)
                              : vec4(0.0);
    c = tint + c * (1.0 - tint.a);

    // Local specular reflections fall away around the curve. Keep straight
    // edges clear instead of drawing a ring around the entire silhouette.
    float facing = dot(normal, direction);
    float spec = pow(max(facing, 0.0), 9.0) + 0.54 * pow(max(-facing, 0.0), 14.0);
    if (fixedLight > 0.5)
        spec = normal.y * normal.y * (normal.y < 0.0 ? 1.0 : 0.72);
    float glint = exp(-abs(depth - 1.2) * 0.87);
    float bloom = max(facing, 0.0) * t * t * 0.22;
    // Stationary controls have no independent content passing underneath.
    // Refract the incident light field without allocating a capture per row.
    vec2 ray = local - 2.0 * offset;
    vec2 delta = ray - light * 1.35;
    float reflection =
        (1.0 - fixedLight) * (1.0 - hasTexture) * 0.28 * exp(-1.8 * dot(delta, delta));
    if (lightFace > 0.5) {
        // On pale backgrounds white alone loses the contour. The grazing
        // reflection is darkest on the flanks and thins to a faint hairline
        // at the poles. Measure it in physical pixels at every scale.
        float strength = min(1.0, highlight / 0.24);
        float rim = 1.0 - smoothstep(0.5, 1.5, depth / edge);
        float flank = normal.x * normal.x;
        float sheen = (1.0 - flank) * exp(-max(0.0, depth - 1.15) * 0.52);
        c *= 0.31;
        c = mix(c, vec4(1.0), sheen * strength);
        c = mix(c, vec4(0.0, 0.0, 0.0, 1.0), (0.12 + 0.13 * flank) * rim * strength);
    } else {
        c = mix(c, vec4(1.0), clamp(highlight * (spec * glint + bloom + reflection), 0.0, 1.0));
    }
    fragColor = vec4(min(c.rgb, vec3(c.a)), c.a) * (qt_Opacity * coverage);
}
