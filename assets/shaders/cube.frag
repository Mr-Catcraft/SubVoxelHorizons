#version 450

layout(location = 0) flat in uint vFaceIndex;
layout(location = 1) flat in uint vBlockId;
layout(location = 2) flat in uint vFlags;
layout(location = 3) in float vAo;
layout(location = 4) flat in float vSunShade;
layout(location = 5) flat in float vTime;
layout(location = 6) centroid in vec3 vWorldPos;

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

const float FACE_SHADE[6] = float[](0.90, 0.72, 1.00, 0.56, 0.82, 0.78);
const float PIXELS_PER_BLOCK = 16.0;
const vec3 SKY_TINT = vec3(1.0, 0.98, 0.95);
const vec3 MIN_AMBIENT = vec3(0.025, 0.028, 0.040);

vec4 unpackLight(uint packedLight) {
    return vec4(
        float(packedLight & 15u),
        float((packedLight >> 4u) & 15u),
        float((packedLight >> 8u) & 15u),
        float((packedLight >> 12u) & 15u)
    ) / 15.0;
}

float lightCurve(float level) {
    return level / (3.0 - 2.0 * level);
}

vec2 faceCoords(uint face) {
    if (face <= 1u) return vWorldPos.xy;
    if (face <= 3u) return vWorldPos.zx;
    return vWorldPos.yz;
}

void main() {
    uint face = vFaceIndex & 7u;
    uint blockId = vBlockId & 0x3Fu;
    bool emissive = (vFlags & 1u) != 0u || blockId == 4u;

    vec4 light = vec4(0.0, 0.0, 0.0, 1.0);
    float ao = vAo;

    if ((vFaceIndex & 8u) != 0u) {
        vec2 uv = (floor(fract(faceCoords(face)) * PIXELS_PER_BLOCK) + 0.5) / PIXELS_PER_BLOCK;
        vec4 light0 = unpackLight(vFaceIndex >> 16u);
        vec4 light1 = unpackLight(vBlockId >> 16u);
        vec4 light2 = unpackLight(vFlags >> 16u);
        vec4 light3 = unpackLight(((vBlockId >> 8u) & 0xFFu) | (vFlags & 0xFF00u));
        light = mix(mix(light0, light1, uv.x), mix(light3, light2, uv.x), uv.y);

        uint packedAo = (vFaceIndex >> 8u) & 0xFFu;
        vec4 corners = vec4(
            float(packedAo & 3u),
            float((packedAo >> 2u) & 3u),
            float((packedAo >> 4u) & 3u),
            float((packedAo >> 6u) & 3u)
        ) / 3.0;
        ao = mix(0.55, 1.0, mix(mix(corners.x, corners.y, uv.x), mix(corners.w, corners.z, uv.x), uv.y));
    }

    vec3 skyLight = SKY_TINT * lightCurve(light.a) * vSunShade;
    float blockLevel = max(light.r, max(light.g, light.b));
    vec3 blockLight = blockLevel > 0.0 ? light.rgb / blockLevel * lightCurve(blockLevel) * 1.25 : vec3(0.0);
    vec3 totalLight = MIN_AMBIENT + skyLight + blockLight * (1.0 - 0.6 * clamp(skyLight, 0.0, 1.0));
    vec3 shade = emissive ? vec3(2.2) : totalLight * FACE_SHADE[face] * ao;

    vec4 finalColor;
    if (blockId == 6u) {
        vec3 waterColor = vec3(0.10, 0.35, 0.65);
        float alpha = 0.6;
        if (face == 2u) {
            float wave = sin(vWorldPos.x * 0.4 + vTime * 1.5) * 0.5 + cos(vWorldPos.z * 0.4 + vTime * 1.2) * 0.5;
            waterColor += vec3(0.05) * wave;
            alpha += 0.05 * wave;
        }
        finalColor = vec4(waterColor * shade, alpha);
    } else {
        finalColor = vec4(mats.colors[blockId].rgb * shade, 1.0);
    }

    vec3 toCam = vWorldPos - pc.camPos.xyz;
    vec3 fogColor = vec3(0.48, 0.66, 0.88);
    float fogDensity = 0.0012;
    if (pc.camPos.y < 64.0) {
        fogColor = vec3(0.1, 0.3, 0.6);
        fogDensity = 0.05;
    }
    float fogFactor = clamp(exp(-dot(toCam, toCam) * fogDensity * fogDensity), 0.0, 1.0);
    finalColor.rgb = mix(fogColor, finalColor.rgb, fogFactor);
    if (blockId == 6u) {
        finalColor.a = mix(1.0, finalColor.a, fogFactor);
    }
    outColor = finalColor;
}
