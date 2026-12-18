// SPDX-License-Identifier: GPL-3.0-only AND Apache-2.0
// Adapted from shayann07/liquidglass 9effb52, ports/qt/LiquidGlass/
// shaders/liquidglass.frag and material.js. Copyright 2026 Shayan.
// Changes: specialize the measured resting lens and in-app Tint 50 for
// local premultiplied Qt textures, shared UVs, tab motion and SDK controls.
// See docs/licenses/liquidglass/{LICENSE,NOTICE}.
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
    float toneLod;
    float highlight;
    vec4 tint;
    vec2 light;
    vec4 textureRect;
    float hasTexture;
    float materialStrength;
    float dark;
    vec2 flow;
    float compression;
};
layout(binding = 1) uniform sampler2D source;

// Upstream GlassRestMap.Measured. Source depth in units of the rim width.
// The Hermite segment rejoins the unbent image with unit slope.
float restSourceMeasured(float u)
{
    if (u >= 0.833333) {
        return u;
    }
    if (u >= 0.729167) {
        float h = 0.104166;
        float t = (u - 0.729167) / h;
        float t2 = t * t;
        float t3 = t2 * t;
        return (2.0 * t3 - 3.0 * t2 + 1.0) * 0.745278 + (t3 - 2.0 * t2 + t) * h * 0.608446 +
               (-2.0 * t3 + 3.0 * t2) * 0.833333 + (t3 - t2) * h * 1.000000;
    }
    if (u >= 0.625000) {
        return 0.681898 + 0.608446 * (u - 0.625000);
    }
    if (u >= 0.532407) {
        return 0.649884 + 0.345750 * (u - 0.532407);
    }
    if (u >= 0.439815) {
        return 0.642755 + 0.076994 * (u - 0.439815);
    }
    if (u >= 0.347222) {
        return 0.661713 - 0.204746 * (u - 0.347222);
    }
    if (u >= 0.300926) {
        return 0.681921 - 0.436496 * (u - 0.300926);
    }
    if (u >= 0.254630) {
        return 0.711296 - 0.634504 * (u - 0.254630);
    }
    if (u >= 0.219907) {
        return 0.741898 - 0.881317 * (u - 0.219907);
    }
    if (u >= 0.185185) {
        return 0.784259 - 1.220005 * (u - 0.185185);
    }
    if (u >= 0.162037) {
        return 0.823079 - 1.677033 * (u - 0.162037);
    }
    if (u >= 0.138889) {
        return 0.875903 - 2.282012 * (u - 0.138889);
    }
    if (u >= 0.127315) {
        return 0.912037 - 3.121998 * (u - 0.127315);
    }
    if (u >= 0.104167) {
        return 0.967593 - 2.400034 * (u - 0.104167);
    }
    if (u >= 0.081019) {
        return 1.025463 - 2.499999 * (u - 0.081019);
    }
    if (u >= 0.057870) {
        return 1.115741 - 3.899868 * (u - 0.057870);
    }
    if (u >= 0.034722) {
        return 1.229167 - 4.900033 * (u - 0.034722);
    }
    if (u >= 0.011574) {
        return 1.412037 - 7.900036 * (u - 0.011574);
    }
    return 1.412037;
}

// Positions are in lens-local logical pixels. A sub-lens can see the
// surrounding area of its owner's capture but never another source.
vec4 backdropAt(vec2 p, float lod)
{
    return textureLod(source, textureRect.xy + p / viewSize * textureRect.zw, lod);
}

vec4 backdropAt(vec2 p)
{
    return backdropAt(p, 0.0);
}

vec4 detailAt(vec2 p, float r)
{
    if (r < 0.25)
        return backdropAt(p);
    return (backdropAt(p + vec2(r, 0.0)) + backdropAt(p - vec2(r, 0.0)) +
            backdropAt(p + vec2(0.0, r)) + backdropAt(p - vec2(0.0, r))) *
           0.25;
}

// Qt port's two staggered six-sample rings. Only textured material
// needs a wide tone estimate. Pre-blurred panes bypass it.
vec4 wideAt(vec2 p, float s)
{
    vec4 sum = backdropAt(p, toneLod);
    const float w1 = 0.6065, w2 = 0.1353;
    for (int i = 0; i < 6; ++i) {
        float a = float(i) * 1.0471976;
        float b = a + 0.5235988;
        sum += backdropAt(p + vec2(cos(a), sin(a)) * s, toneLod) * w1;
        sum += backdropAt(p + vec2(cos(b), sin(b)) * (2.0 * s), toneLod) * w2;
    }
    return sum / (1.0 + 6.0 * (w1 + w2));
}

vec3 straightColor(vec4 c)
{
    return c.rgb / max(c.a, 0.0001);
}

vec4 materialAt(vec2 base, vec2 push, float edgeWeight)
{
    vec2 p = base + push;
    float reach = materialStrength > 0.0 ? blur / 18.0 : blur * .25;
    vec4 detail = detailAt(p, reach * (1.0 - edgeWeight));
    if (dispersion > 0.0 && edgeWeight > 0.0) {
        vec2 split = push * dispersion * edgeWeight;
        detail.r = mix(detail.r, straightColor(backdropAt(p + split)).r * detail.a, edgeWeight);
        detail.b = mix(detail.b, straightColor(backdropAt(p - split)).b * detail.a, edgeWeight);
    }
    // Transparent overlays must not grow an opaque halo over the artwork.
    if (materialStrength == 0.0 || detail.a == 0.0)
        return detail;
    vec3 sharp = straightColor(detail);
    vec3 bg = sharp;
    if (blur > 0.0) {
        vec4 wide = wideAt(base, min(15.5, 15.5 * blur / 6.0));
        vec3 tone = straightColor(wide);
        vec3 delta = sharp - tone;
        vec3 body = tone + delta * mix(.273, .277, dark) + abs(delta) * mix(.22, -.22, dark);
        // Keep the refracted image in the shoulder. Averaging it back
        // into the unshifted tone here would cancel the strongest bend.
        bg = mix(body, sharp, .86 * edgeWeight);
    }
    // The upstream per-channel bow and chroma correction cancel on the
    // chromatic component. Apply the bow once to the neutral axis.
    bg = clamp(bg, 0.0, 1.0);
    float y = dot(bg, vec3(.2126, .7152, .0722));
    vec3 gain = mix(vec3(.988, .952, .979), vec3(1.317, 1.256, 1.314), dark);
    vec3 slope = mix(vec3(-.076, .028, -.045), vec3(-.427, -.351, -.429), dark);
    float opacity = mix(127.0, 102.0, dark) / 255.0;
    float grey = mix(y, 1.0 - dark, opacity) + mix(5.5, 31.72, dark) / 255.0 +
                 dark * (101.01 / 255.0) * y * (1.0 - y);
    // Leave headroom for reflected light on Echo's nearly white canvas.
    grey -= (1.0 - dark) * .064 * smoothstep(.66, 1.0, y);
    vec3 col = grey + (bg - y) * (gain + slope * y);
    return vec4(mix(sharp, clamp(col, 0.0, 1.0), materialStrength) * detail.a, detail.a);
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
    if (coverage <= 0.0) {
        fragColor = vec4(0.0);
        return;
    }

    float limit = min(halfSize.x, halfSize.y);
    float band = min(.72 * limit, thickness * .88);
    float u = clamp(depth / max(band, .001), 0.0, 1.0);
    float rim = 1.0 - u;
    float shift = 0.0;
    if (u < 1.0 && refraction > 0.0) {
        float corner = smoothstep(-max(.2 * cornerRadius, 1.0), 0.0, min(q.x, q.y));
        // Preserve the measured fold along long player edges too. A square
        // sidebar still has a flat face, with no rounded lens at its seam.
        corner = mix(corner, 1.0, smoothstep(.5, .85, cornerRadius / limit));
        float fold = max(corner, .8 * smoothstep(.0, .5, cornerRadius / limit));
        float rest = mix(u + .06 * rim * rim, restSourceMeasured(u), fold);
        float formed = u < .28   ? .71 + 1.2857 * (.28 - u)
                       : u < .52 ? .70
                       : u < .9  ? .71 + .5 * (u - .52)
                                 : u;
        float src = mix(rest, formed, clamp(compression, 0.0, 1.0));
        shift = max(0.0, src - u) * band * smoothstep(0.0, 1.5, depth / edge);
    }
    vec2 local = p / halfSize;
    vec2 wave = flow * (.88 - .76 * rim * rim);
    wave += compression * vec2(local.x, -local.y) * u * 1.4;
    vec2 base = qt_TexCoord0 * viewSize - wave * min(thickness, limit) * refraction;
    // Add a small longitudinal curvature to the broad face. Pure normal
    // displacement leaves a vertical cover edge perfectly straight.
    vec2 slope = normal + .32 * local * (1.0 - abs(normal));
    vec2 push = -slope * shift * (refraction / .65);
    vec4 c = hasTexture > .5 ? materialAt(base, push, rim * rim) : vec4(0.0);
    // Theme tints already sit over a toned substrate. SDK tint remains
    // an exact, premultiplied source-over operation.
    vec4 wash = tint * (1.0 - .68 * materialStrength * hasTexture);
    c = wash + c * (1.0 - wash.a);

    // Measured resting chamfer and inward glow, with an inset contour
    // so the geometry and the host's clip remain identical at every DPR.
    if (highlight > 0.0) {
        float facing = abs(dot(normal, light / max(length(light), .05)));
        float bevel = min(1.6, limit);
        float chamfer = 1.0 - smoothstep(-.201 * bevel, .835 * bevel, depth);
        float glow = .05 * exp(-max(depth - .67 * bevel, 0.0) / bevel) * facing;
        float shine = highlight * (pow(facing, 2.6) * chamfer + glow / .27);
        float contour = (1.0 - smoothstep(.55, 1.55, depth / edge)) * (1.0 - .78 * facing);
        float shadow = contour * highlight * mix(.58, .25, dark);
        if (materialStrength > 0.0) {
            // The outer reflection and the darker, inward-facing shoulder
            // are distinct even when there is no image behind the glass.
            float shoulder = smoothstep(.35, 1.9, depth) * rim * rim;
            float glint = pow(facing, 5.0);
            shadow += highlight * shoulder * (.66 - .36 * glint);
            shine += highlight * (.62 * chamfer * glint + .24 * rim * rim * glint);
        }
        c = mix(c, vec4(0.0, 0.0, 0.0, 1.0), shadow);
        c.rgb += vec3(shine);
        c.a += (1.0 - c.a) * min(shine, 1.0);
    }
    fragColor = vec4(min(c.rgb, vec3(c.a)), c.a) * (qt_Opacity * coverage);
}
