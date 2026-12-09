#version 450

layout(location = 0) flat in uint vFaceIndex;
layout(location = 1) flat in uint vBlockId;
layout(location = 2) flat in uint vFlags;
layout(location = 3) in float vAo;
layout(location = 4) flat in float vSunShade;
layout(location = 5) flat in float vTime;
layout(location = 6) in vec3 vWorldPos;

layout(set = 0, binding = 1) uniform MaterialTable {
    vec4 colors[64];
} mats;

layout(location = 0) out vec4 outColor;

const float FACE_SHADE[6] = float[](
    0.90, 0.72, 1.00, 0.56, 0.82, 0.78
);

void main() {
    vec3 base = mats.colors[vBlockId].rgb;
    float shade = ((vFlags & 1u) != 0u) ? 1.15 : (FACE_SHADE[vFaceIndex] * vAo * vSunShade);

    if (vBlockId == 6u) {
        vec3 waterColor = vec3(0.10, 0.35, 0.65);
        float alpha = 0.6;

        if (vFaceIndex == 2u) {
            float wave = sin(vWorldPos.x * 0.4 + vTime * 1.5) * 0.5 + cos(vWorldPos.z * 0.4 + vTime * 1.2) * 0.5;
            waterColor += vec3(0.05) * wave;
            alpha += 0.05 * wave;
        }

        outColor = vec4(waterColor * shade, alpha);
    } else {
        outColor = vec4(base * shade, 1.0);
    }
}
