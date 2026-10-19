#version 440
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 fragmentColor;
layout(binding = 1) uniform sampler2D imageTexture;

vec4 premultipliedTexel(ivec2 position, ivec2 dimensions)
{
    vec4 color = texelFetch(imageTexture, clamp(position, ivec2(0), dimensions - ivec2(1)), 0);
    return vec4(color.rgb * color.a, color.a);
}

void main()
{
    // Interpolate premultiplied texels, not straight colors. RGB hidden under
    // transparent pixels must not produce dark/colored halos when zooming.
    // Keep one straight-alpha source texture for exact source readback.
    ivec2 dimensions = textureSize(imageTexture, 0);
    vec2 position = uv * vec2(dimensions) - vec2(0.5);
    ivec2 base = ivec2(floor(position));
    vec2 fraction = fract(position);
    vec4 top = mix(premultipliedTexel(base, dimensions),
                   premultipliedTexel(base + ivec2(1, 0), dimensions), fraction.x);
    vec4 bottom = mix(premultipliedTexel(base + ivec2(0, 1), dimensions),
                      premultipliedTexel(base + ivec2(1, 1), dimensions), fraction.x);
    fragmentColor = mix(top, bottom, fraction.y);
}
