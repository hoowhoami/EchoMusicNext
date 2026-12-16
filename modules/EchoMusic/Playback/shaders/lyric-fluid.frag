#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf
{
    mat4 qt_Matrix;
    float qt_Opacity;
    float aspect;
    float albumAspect;
    float oldAspect;
    float full;
    float mode;
    float blend;
    float hasPrevious;
    vec4 baseColor;
    float backgroundOpacity;
    vec2 albumInset;
    vec2 oldInset;
    float videoMix;
};
layout(binding = 1) uniform sampler2D source;
layout(binding = 2) uniform sampler2D previous;
layout(binding = 3) uniform sampler2D album;
layout(binding = 4) uniform sampler2D oldAlbum;
layout(binding = 5) uniform sampler2D videoAlbum;
vec2 crop(vec2 uv, float ratio)
{
    return (uv - 0.5) * min(vec2(1), vec2(ratio, 1.0 / ratio)) + 0.5;
}
vec4 compose(sampler2D scene, sampler2D image, float ratio, vec2 inset, float motion)
{
    vec2 uv = qt_TexCoord0;
    vec2 coord = mode == 1.0 ? crop((uv - 0.5) / 1.5 + 0.5, aspect / ratio) : uv;
    vec4 art = mode == 0.0 ? baseColor : texture(scene, coord);
    if (mode == 1.0 || mode == 2.0)
        art.rgb *= 0.5;
    // Fade only the completed backdrop, then composite the foreground album.
    art = (art + baseColor * (1.0 - art.a)) * backgroundOpacity;
    if (full > 0.5 && uv.x < 0.6) {
        vec2 retained = 1.0 - 2.0 * inset;
        vec2 coverUv =
            crop(vec2(uv.x / 0.6, uv.y), aspect * 0.6 * retained.y / (ratio * retained.x));
        coverUv = inset + coverUv * retained;
        vec4 cover = texture(image, coverUv);
        if (motion > 0.0) {
            vec4 frame = texture(videoAlbum, coverUv) * motion;
            cover = frame + cover * (1.0 - frame.a);
        }
        cover.rgb *=
            1.0 - 0.56 * smoothstep(0.69, 1.0, uv.y) - 0.26 * (1.0 - smoothstep(0.0, 0.18, uv.y));
        cover *= 1.0 - smoothstep(0.08, 0.60, uv.x);
        art = cover + art * (1.0 - cover.a);
    }
    return art;
}
void main()
{
    vec4 background = compose(source, album, albumAspect, albumInset, videoMix);
    if (blend < 1.0) {
        vec4 old = hasPrevious > 0.5 ? compose(previous, oldAlbum, oldAspect, oldInset, 0.0)
                                     : baseColor * backgroundOpacity;
        background = mix(old, background, blend);
    }
    vec2 pixel = floor(gl_FragCoord.xy);
    float a = fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
    float b = fract(52.9829189 * fract(dot(pixel + 17.0, vec2(0.06711056, 0.00583715))));
    // Fixed sub-LSB dither only, independent of scene brightness and time.
    background.rgb += (a - b) / 255.0 * background.a;
    fragColor = background * qt_Opacity;
}
