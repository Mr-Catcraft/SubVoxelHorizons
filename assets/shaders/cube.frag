#version 450

layout(location = 0) flat in uint vFaceIndex;
layout(location = 1) flat in uint vBlockId;
layout(location = 2) flat in uint vFlags;
layout(location = 3) in float vAo;
layout(location = 4) flat in float vSunShade;
layout(location = 5) flat in float vTime;
layout(location = 6) in vec3 vWorldPos;

layout(push_constant) uniform PushConstants {
    mat4 viewProj;
    vec4 chunkOriginAndSun;
    vec4 camPos;
    float time;
} pc;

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
    vec4 finalColor;

    if (vBlockId == 6u) {
        vec3 waterColor = vec3(0.10, 0.35, 0.65);
        float alpha = 0.6;
        if (vFaceIndex == 2u) {
            float wave = sin(vWorldPos.x * 0.4 + vTime * 1.5) * 0.5 + cos(vWorldPos.z * 0.4 + vTime * 1.2) * 0.5;
            waterColor += vec3(0.05) * wave;
            alpha += 0.05 * wave;
        }
        finalColor = vec4(waterColor * shade, alpha);
    } else {
        finalColor = vec4(base * shade, 1.0);
    }

    if ((vFlags & 1u) != 0u) {
        finalColor.rgb *= 2.2;
    }

    vec3 toCam = vWorldPos - pc.camPos.xyz;
    vec3 fogColor = vec3(0.48, 0.66, 0.88);
    float fogDensity = 0.0012;

    if (pc.camPos.y < 64.0) {
        fogColor = vec3(0.1, 0.3, 0.6);
        fogDensity = 0.05;
    }

    float fogFactor = exp(-dot(toCam, toCam) * fogDensity * fogDensity);
    fogFactor = clamp(fogFactor, 0.0, 1.0);

    finalColor.rgb = mix(fogColor, finalColor.rgb, fogFactor);
    if (vBlockId == 6u) {
        finalColor.a = mix(1.0, finalColor.a, fogFactor);
    }

    outColor = finalColor;
}
