#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf
{
    mat4 qt_Matrix;
    float qt_Opacity;
    float time;
    float aspect;
    int styleIndex;
};
layout(binding = 1) uniform sampler2D source;

float hash(vec2 p)
{
    vec3 q = fract(p.xyx * vec3(.1031, .1030, .0973));
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}
float noise(vec2 p)
{
    vec2 i = floor(p), u = fract(p);
    u *= u * (3.0 - 2.0 * u);
    return mix(mix(hash(i), hash(i + vec2(1, 0)), u.x),
               mix(hash(i + vec2(0, 1)), hash(i + 1.0), u.x), u.y);
}
float clouds(vec2 p)
{
    float f = 0.0;
    float w = 0.55;
    for (int i = 0; i < 5; ++i) {
        f += w * noise(p);
        w *= .5;
        p = mat2(1.62, 1.26, -1.26, 1.62) * p + 8.3;
    }
    return f;
}
// Grain is fixed in the scene. Neither its position nor its intensity depends
// on the animated wash, so isolated specks cannot flicker as a crest passes.
vec3 sand(vec2 p, float t, vec3 tint, vec3 light)
{
    float angle = .36 + .29 * sin(t * .52);
    vec2 q = mat2(cos(angle), sin(angle), -sin(angle), cos(angle)) * (p - vec2(0., .5));
    float edge = q.y - .1 * sin(2.6 * q.x + t) - .12 * cos(t * .73);
    float wash = exp(-abs(edge) * (edge > 0.0 ? 21.0 : 3.0));
    float sheen = .52 + .48 * sin(1.75 * q.x + t * .77);
    vec3 silk = mix(vec3(.45, .42, .48), mix(tint, light, sheen), .55);
    float grains = .14 * pow(noise(p * 260.0), 5.0) + .04 * pow(noise(p * 151.0), 4.0);
    vec3 base = vec3(.065, .061, .074) + tint * (.08 + .16 * (1.0 - smoothstep(-.46, .18, edge)));
    return base + silk * wash * (.4 + .53 * sheen) + grains;
}
vec3 dunes(vec2 p, float t, vec3 tint, vec3 light)
{
    vec3 color = vec3(.038, .024, .061) + .07 * tint;
    vec3 gold = mix(vec3(1.0, .67, .31), light, .45);
    for (int i = 0; i < 3; ++i) {
        float k = float(i);
        float x = p.x * (2.5 + .46 * k) + t * (.45 + k * .12) + k * 3.4;
        float ridge = .30 + .24 * k + .18 * sin(x) + .065 * sin(2.1 * x - t);
        float d = p.y - ridge;
        float streak = sin(115.0 * d + 3.0 * sin(1.6 * x + t) + 14.0 * sin(4.5 * d - x));
        vec3 silk = mix(tint, gold, .25 + .65 * smoothstep(-1., 1., sin(x))) * (.3 + .06 * streak);
        color += gold * .13 * exp(-abs(d) * 11.0);
        color =
            mix(color, .05 * tint + silk * exp(-max(0.0, d) * 11.0), smoothstep(-.005, .005, d));
        color += gold * (.46 * exp(-abs(d) * 125.0) + .19 * exp(-abs(d) * 32.0));
    }
    return color;
}
vec3 aurora(vec2 p, float t, vec3 tint)
{
    vec3 color = vec3(.018, .044, .123) + .035 * tint;
    for (int i = 0; i < 2; ++i) {
        float k = float(i);
        float x = p.x + .16 * p.y + .08 * sin(p.y * 3.0 + t) + .07 * t + k * 1.5;
        float y = .59 + .20 * sin(3.8 * x + t * .36) + .06 * sin(8.7 * x - t * .52) - p.y;
        float folds = .5 + .35 * noise(vec2(x * 36.0, t * .6)) + .15 * noise(vec2(x * 135., t));
        vec3 hue = mix(vec3(.09, .97, .73), vec3(.48, .26, 1.), smoothstep(.01, .34, y + k * .19));
        color += mix(hue, tint, .19) * folds * exp(-abs(y) * (y < 0. ? 24. : 5.)) *
                 (.6 + .4 * sin(x * 4. + t));
    }
    return color;
}
vec3 ripples(vec2 p, float t, vec3 tint, vec3 light)
{
    vec2 q = p * vec2(4., 6.5);
    q += .55 * sin(q.yx * 1.6 + t) + .24 * sin(q * 2.8 - t * .7);
    float swell = .5 + .5 * sin(q.x * .82 + q.y + t);
    vec3 color = mix(vec3(.006, .07, .17), vec3(.01, .40, .47) + tint * .16, swell);
    float lines = 0.;
    for (int i = 0; i < 3; ++i) {
        q = mat2(.82, .57, -.57, .82) * q;
        q += .55 * cos(q.yx * 1.85 + t + float(i));
        float d = abs(sin(q.x + t * .47) + .6 * sin(q.y - t * .83));
        lines += .33 * exp(-d * 7.) + .37 * exp(-d * 32.);
    }
    return color * (.88 - .34 * p.y) + mix(vec3(.41, .92, 1.), light, .33) * lines * .48;
}
vec3 galaxy(vec2 p, float t, vec3 tint, vec3 light)
{
    vec2 q = p + vec2(.023 * t, 0.);
    float dust = clouds(q * 4.4 + vec2(0., .06 * t));
    float band = exp(-abs(p.y - .47 + p.x * .61 + .35 * (dust - .5)) * 6.);
    float fog = clouds(q * 9. + dust * 2.);
    vec3 color = vec3(.018, .026, .083) + tint * .034;
    color +=
        mix(vec3(.12, .21, .65), mix(vec3(.68, .21, .69), light, .34), smoothstep(.23, .76, dust)) *
        (dust * .44 + band * fog);
    color += vec3(.82, .68, 1.) * band * smoothstep(.45, .85, fog) * .46;
    return color;
}
void main()
{
    vec2 p = vec2((qt_TexCoord0.x - .5) * aspect, qt_TexCoord0.y);
    vec3 tint = (texture(source, vec2(.28, .34)).rgb + texture(source, vec2(.68, .76)).rgb) * .5;
    vec3 light = texture(source, vec2(.52, .42)).rgb;
    float t = time * .34;
    vec3 color;
    if (styleIndex == 0)
        color = sand(p, t, tint, light);
    else if (styleIndex == 1)
        color = aurora(p, t, tint);
    else if (styleIndex == 2)
        color = ripples(p, t, tint, light);
    else if (styleIndex == 3)
        color = galaxy(p, t, tint, light);
    else
        color = dunes(p, t, tint, light);
    float shade = 1.0 - .36 * smoothstep(.30, .66, qt_TexCoord0.x) - .28 * smoothstep(.76, 1., p.y);
    fragColor = vec4(color * shade, 1.) * qt_Opacity;
}
