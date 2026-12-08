#version 450

layout(location = 0) flat in uint vFaceIndex;
layout(location = 1) flat in uint vBlockId;
layout(location = 2) flat in uint vFlags;
layout(location = 3) in float vAo;
layout(location = 4) flat in float vSunShade;

layout(set = 0, binding = 1) uniform MaterialTable {
    vec4 colors[64];
} mats;

layout(location = 0) out vec4 outColor;

const float FACE_SHADE[6] = float[](
    0.90, // +Z
    0.72, // -Z
    1.00, // +Y
    0.56, // -Y
    0.82, // +X
    0.78  // -X
);

void main() {
    vec3 base = mats.colors[vBlockId].rgb;
    float shade = ((vFlags & 1u) != 0u) ? 1.15 : (FACE_SHADE[vFaceIndex] * vAo * vSunShade);
    outColor = vec4(base * shade, 1.0);
}
