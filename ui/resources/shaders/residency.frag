#version 440
layout(location = 0) in vec2 uv;
layout(location = 1) in vec2 canvasPosition;
layout(location = 0) out vec4 fragmentColor;
layout(std140, binding = 0) uniform Transform {
    mat4 mvp;
    mat4 logical;
    vec4 stage;
    vec4 checkerA;
    vec4 checkerB;
    vec4 options;
    vec4 checkerOrigin;
    vec4 textureTransform;
} transform;
layout(binding = 1) uniform sampler2D imageTexture;

vec4 premultipliedTexel(ivec2 position, ivec2 dimensions)
{
    vec4 color = texelFetch(imageTexture, clamp(position, ivec2(0), dimensions - ivec2(1)), 0);
    if (transform.options.w > 1.5)
        return vec4(color.rgb, 1.0);
    return transform.options.w > 0.5 ? color : vec4(color.rgb * color.a, color.a);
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
    if (transform.options.x > 0.5) {
        vec3 background = transform.stage.rgb;
        if (transform.options.y > 0.5) {
            vec2 cell = floor((canvasPosition - transform.checkerOrigin.xy) / transform.options.z);
            background = mod(cell.x + cell.y, 2.0) < 1.0
                ? transform.checkerA.rgb : transform.checkerB.rgb;
        }
        fragmentColor = vec4(fragmentColor.rgb + background * (1.0 - fragmentColor.a), 1.0);
    }
}
