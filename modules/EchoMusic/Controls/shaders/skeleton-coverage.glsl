// SPDX-License-Identifier: GPL-3.0-only
vec4 skeletonCoverage(vec2 coords, vec2 size, float corner)
{
    vec2 halfSize = size * 0.5;
    float radius = min(corner, min(halfSize.x, halfSize.y));
    vec2 q = abs(coords * size - halfSize) - halfSize + radius;
    float distance = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
    float edge = max(fwidth(distance), 0.001);
    float mask = 1.0 - smoothstep(-edge * 0.5, edge * 0.5, distance);
    float highlight = max(0.0, 1.0 - abs(coords.x - (phase * 2.0 - 1.0)));
    return shimmerColor * (qt_Opacity * highlight * mask);
}
