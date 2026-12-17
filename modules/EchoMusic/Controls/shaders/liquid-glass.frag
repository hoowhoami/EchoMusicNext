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
    vec2 flow;
    float compression;
    vec4 tone;
    vec4 paneBase;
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

// Quartic bezel profile, viewed head-on through glass of index 1.5.
// The ratio is tan(incidence - transmission), from Snell's law.
float bezelSlope(float u)
{
    float u3 = u * u * u;
    vec2 n = normalize(vec2(pow(max(0.0, 1.0 - u * u3), 0.75), u3));
    float s = n.y / 1.5;
    float c = sqrt(1.0 - s * s);
    return (n.y * c - n.x * s) / (n.x * c + n.y * s);
}

// Join the two ends of a moving tab. Distance and its gradient blend together
// so the join has one refracting contour with no interior rim.
float joinedDepth(vec2 a, vec2 b, float radius, float blend, out vec2 normal)
{
    float l = length(a);
    float r = length(b);
    float weight = clamp(0.5 + (l - r) / (2.0 * blend), 0.0, 1.0);
    vec2 gradient = mix(a / max(l, 0.001), b / max(r, 0.001), weight);
    normal = gradient / max(length(gradient), 0.001);
    return radius - mix(l, r, weight) + blend * weight * (1.0 - weight);
}

void main()
{
    vec2 halfSize = viewSize * 0.5;
    vec2 p = (qt_TexCoord0 - 0.5) * viewSize;
    vec2 q = abs(p) - halfSize + cornerRadius;
    vec2 arc = max(q, 0.0);
    float depth = cornerRadius - length(arc) - min(max(q.x, q.y), 0.0);
    vec2 normal;
    if (flow.x != 0.0 && halfSize.x > halfSize.y) {
        // Smooth union of two capsules, following MyGo's glass.Group.
        // Only the two inner ends move apart. Blend the distance and its
        // gradient together so the neck refracts as one continuous lens.
        float extent = halfSize.x - cornerRadius;
        float stretch = min(1.0, abs(flow.x) * 1.25);
        float gap = min(extent, cornerRadius * 0.91 * stretch);
        float joint = -sign(flow.x) * (extent - gap) * 0.16 * stretch;
        vec2 left = p - vec2(clamp(p.x, -extent, joint - gap), 0.0);
        vec2 right = p - vec2(clamp(p.x, joint + gap, extent), 0.0);
        depth = joinedDepth(left, right, cornerRadius, max(0.001, gap * stretch * 0.68), normal);
    } else {
        // Widen the bend inside tight corners to avoid diagonal seams.
        float bendRadius = max(cornerRadius, max(0.5, 1.6 * depth));
        vec2 bend = max(abs(p) - halfSize + min(bendRadius, min(halfSize.x, halfSize.y)), 0.0);
        normal = sign(p) * bend / max(length(bend), 0.0001);
    }
    float edge = max(length(vec2(dFdx(depth), dFdy(depth))), 0.0001);
    float coverage = clamp(0.5 + depth / edge, 0.0, 1.0);
    float limit = min(halfSize.x, halfSize.y);
    // A curved cross section displaces samples across the body, with a
    // much steeper slope at the meniscus. Pressure changes the focal length.
    float band = max(0.001, min(min(limit, 36.0), thickness * 2.6));
    float t = clamp(1.0 - depth / band, 0.0, 1.0);
    float slope = bezelSlope(t);
    float focus = min(2.0 * thickness * refraction, 1.25 * limit);
    vec2 direction = light / max(length(light), 0.05);
    // Tangential magnification bends a straight line crossing a long pill,
    // including away from the two round ends.
    vec2 local = p / halfSize;
    vec2 tangent = local * (1.0 - local * local) * (1.0 - abs(normal));
    // Bend the interior in the direction of motion. The rim has less
    // freedom to move, so a straight line through the glass flexes.
    vec2 wave = flow * (0.88 - 0.76 * t * t);
    wave += compression * vec2(local.x, -local.y) * (1.0 - t) * 1.4;
    vec2 offset =
        (normal * slope + tangent * (0.09 + 0.65 * t * t) + light * 0.18 * (1.0 - t) + wave) *
        focus / viewSize;
    vec4 c = hasTexture > 0.5 ? sampleGlass(qt_TexCoord0 - offset, offset * dispersion * 0.65)
                              : vec4(0.0);
    // A scrolling edge contributes only the colour of the passing rows.
    // Restore the same base used at rest before applying the pane tone.
    c += paneBase * (1.0 - c.a);
    if (fixedLight > 0.5 && c.a > 0.0001) {
        vec3 rgb = clamp(c.rgb / c.a, 0.0, 1.0);
        float luma = dot(rgb, vec3(0.2126, 0.7152, 0.0722));
        float mapped = mix(tone.y, tone.x, pow(max(0.0, 1.0 - luma), tone.z));
        c.rgb = clamp(mapped + (rgb - luma) * (tone.y - tone.x) * tone.w, 0.0, 1.0) * c.a;
    }
    c = tint + c * (1.0 - tint.a);

    // Local specular reflections fall away around the curve. Keep straight
    // edges clear instead of drawing a ring around the entire silhouette.
    float facing = dot(normal, direction);
    float spec = pow(max(facing, 0.0), 9.0) + 0.54 * pow(max(-facing, 0.0), 14.0);
    if (fixedLight > 0.5)
        spec = normal.y * normal.y * (normal.y < 0.0 ? 1.0 : 0.72);
    float glint = exp(-max(0.0, depth / edge - 0.75) * 1.1);
    float bloom = max(facing, 0.0) * t * t * 0.22;
    // Stationary controls have no independent content passing underneath.
    // Refract the incident light field without allocating a capture per row.
    vec2 ray = local - 2.0 * offset;
    vec2 delta = ray - light * 1.35;
    float reflection =
        (1.0 - fixedLight) * (1.0 - hasTexture) * 0.28 * exp(-1.8 * dot(delta, delta));
    // The same displacement carries a broad reflection across untextured
    // controls. At rest the directional light field is unchanged.
    if (compression != 0.0 || any(notEqual(flow, vec2(0.0)))) {
        float crest = local.y + 0.65 - 1.9 * compression - 0.9 * flow.y + 0.25 * local.x * local.x;
        float sheen = abs(compression) * (1.0 - smoothstep(0.0, 0.75, abs(crest)));
        sheen += max(0.0, dot(normal, flow)) * t * t;
        c = mix(c, vec4(1.0), min(0.22, highlight * sheen));
    }
    if (lightFace > 0.5) {
        // On pale backgrounds white alone loses the contour. The grazing
        // reflection is darkest on the flanks and thins to a faint hairline
        // at the poles. Measure it in physical pixels at every scale.
        float strength = min(1.0, highlight / 0.24);
        float rim = 1.0 - smoothstep(0.5, 1.5, depth / edge);
        float flank = normal.x * normal.x;
        float sheen = (1.0 - flank) * exp(-max(0.0, depth - 1.15) * 0.52);
        c *= 0.31;
        c = mix(c, vec4(1.0), min(1.0, sheen * (highlight / 0.24)));
        c = mix(c, vec4(0.0, 0.0, 0.0, 1.0), (0.12 + 0.13 * flank) * rim * strength);
    } else {
        c = mix(c, vec4(1.0), clamp(highlight * (spec * glint + bloom + reflection), 0.0, 1.0));
    }
    fragColor = vec4(min(c.rgb, vec3(c.a)), c.a) * (qt_Opacity * coverage);
}
