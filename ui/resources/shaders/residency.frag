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
    vec4 gradingFlags;     // x: lut3dEnabled, y: liveGradingEnabled, z: lutEdgeSize (33), w: curveEnabled
    vec4 exposureWb;       // x: rGain, y: gGain, z: bGain, w: brightnessNorm
    vec4 toneWeights;      // x: highlightsNorm, y: shadowsNorm, z: whitesNorm, w: blacksNorm
    vec4 contrastSatVib;   // x: contrast, y: saturation, z: vibranceNorm, w: invGamma
    vec4 splitOptions;     // x: viewMode (0=before,1=split,2=after), y: splitU, z: clipOverlay, w: stripStrideX (35)
    vec4 gradingReserved;
} transform;
layout(binding = 1) uniform sampler2D imageTexture;
layout(binding = 2) uniform sampler2D displayLutTexture;
layout(binding = 3) uniform sampler2D curveLutTexture;

vec4 premultipliedTexel(ivec2 position, ivec2 dimensions)
{
    vec4 color = texelFetch(imageTexture, clamp(position, ivec2(0), dimensions - ivec2(1)), 0);
    if (transform.options.w > 1.5)
        return vec4(color.rgb, 1.0);
    return transform.options.w > 0.5 ? color : vec4(color.rgb * color.a, color.a);
}

float applyChannelTone(float v01, float gain)
{
    float v = v01 * gain;
    float inv = 1.0 - v;
    v += transform.toneWeights.y * inv * inv * 0.5;
    v += transform.toneWeights.x * v * v * 0.5;
    v += transform.toneWeights.z * v * v * v * 0.25;
    float invBlacks = 1.0 - v;
    v += transform.toneWeights.w * invBlacks * invBlacks * invBlacks * 0.25;
    v += transform.exposureWb.w * 0.5;
    v = (v - 0.5) * transform.contrastSatVib.x + 0.5;
    v = clamp(v, 0.0, 1.0);
    return pow(max(v, 0.0), transform.contrastSatVib.w);
}

vec3 applyParametricGrading(vec3 straightRgb)
{
    vec3 c = vec3(
        applyChannelTone(straightRgb.r, transform.exposureWb.x),
        applyChannelTone(straightRgb.g, transform.exposureWb.y),
        applyChannelTone(straightRgb.b, transform.exposureWb.z)
    );
    if (transform.gradingFlags.w > 0.5) {
        c.r = texture(curveLutTexture, vec2((c.r * 255.0 + 0.5) / 256.0, 0.5)).r;
        c.g = texture(curveLutTexture, vec2((c.g * 255.0 + 0.5) / 256.0, 0.5)).g;
        c.b = texture(curveLutTexture, vec2((c.b * 255.0 + 0.5) / 256.0, 0.5)).b;
    }
    float sat = transform.contrastSatVib.y;
    float vib = transform.contrastSatVib.z;
    if (abs(sat - 1.0) > 1e-4 || abs(vib) > 1e-4) {
        float luma = dot(c, vec3(0.299, 0.587, 0.114));
        float maxC = max(c.r, max(c.g, c.b));
        float minC = min(c.r, min(c.g, c.b));
        float curSat = clamp(maxC - minC, 0.0, 1.0);
        float factor = max(0.0, sat + vib * (1.0 - curSat));
        c = clamp(vec3(luma) + (c - vec3(luma)) * factor, vec3(0.0), vec3(1.0));
    }
    return clamp(c, vec3(0.0), vec3(1.0));
}

vec3 sampleLut3DStrip(vec3 rgb)
{
    vec3 c = clamp(rgb, vec3(0.0), vec3(1.0));
    float edge = transform.gradingFlags.z;
    float strideX = transform.splitOptions.w;
    float stripW = strideX * edge;
    float bf = c.b * (edge - 1.0);
    float b0 = floor(bf);
    float b1 = min(b0 + 1.0, edge - 1.0);
    float fb = bf - b0;
    float rx = 1.5 + c.r * (edge - 1.0);
    float gy = (0.5 + c.g * (edge - 1.0)) / edge;
    vec3 s0 = texture(displayLutTexture, vec2((b0 * strideX + rx) / stripW, gy)).rgb;
    vec3 s1 = texture(displayLutTexture, vec2((b1 * strideX + rx) / stripW, gy)).rgb;
    return clamp(mix(s0, s1, fb), vec3(0.0), vec3(1.0));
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

    bool wantGrading = transform.gradingFlags.y > 0.5;
    bool wantLut3d   = transform.gradingFlags.x > 0.5;
    if ((wantGrading || wantLut3d) && fragmentColor.a > 1e-5) {
        vec3 straight = clamp(fragmentColor.rgb / fragmentColor.a, vec3(0.0), vec3(1.0));
        if (wantGrading) {
            bool showBefore = (transform.splitOptions.x < 0.5)
                || (transform.splitOptions.x < 1.5 && uv.x < transform.splitOptions.y);
            if (!showBefore) {
                straight = applyParametricGrading(straight);
                if (transform.splitOptions.z > 0.5) {
                    float mx = max(straight.r, max(straight.g, straight.b));
                    float mn = min(straight.r, min(straight.g, straight.b));
                    bool clipH = mx >= (254.0 / 255.0);
                    bool clipL = mn <= (1.0 / 255.0);
                    if ((clipH || clipL) && mod(floor((canvasPosition.x + canvasPosition.y) / 3.0), 2.0) < 1.0) {
                        straight = clipH ? vec3(1.0, 40.0 / 255.0, 40.0 / 255.0)
                                         : vec3(40.0 / 255.0, 110.0 / 255.0, 1.0);
                    }
                }
            }
            if (transform.splitOptions.x > 0.5 && transform.splitOptions.x < 1.5) {
                if (abs(uv.x - transform.splitOptions.y) * float(max(dimensions.x, 1)) < 1.25) {
                    straight = vec3(1.0);
                    fragmentColor.a = 1.0;
                }
            }
        }
        if (wantLut3d) {
            straight = sampleLut3DStrip(straight);
        }
        fragmentColor = vec4(straight * fragmentColor.a, fragmentColor.a);
    }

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
