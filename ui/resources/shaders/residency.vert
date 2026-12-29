#version 440
layout(location = 0) in vec2 position;
layout(location = 1) in vec2 texCoord;
layout(location = 0) out vec2 uv;
layout(location = 1) out vec2 canvasPosition;
layout(std140, binding = 0) uniform Transform {
    mat4 mvp;
    mat4 logical;
    vec4 stage;
    vec4 checkerA;
    vec4 checkerB;
    vec4 options;
    vec4 checkerOrigin;
    vec4 textureTransform;
    vec4 gradingFlags;
    vec4 exposureWb;
    vec4 toneWeights;
    vec4 contrastSatVib;
    vec4 splitOptions;
    vec4 gradingReserved;
} transform;
void main()
{
    uv = texCoord * transform.textureTransform.xy + transform.textureTransform.zw;
    canvasPosition = (transform.logical * vec4(position, 0.0, 1.0)).xy;
    gl_Position = transform.mvp * vec4(position, 0.0, 1.0);
}
