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

layout(std430, set = 0, binding = 3) readonly buffer VoxelVolume {
    uint data[];
} voxels;

layout(location = 0) out vec4 outColor;

const float FACE_SHADE[6] = float[](0.84, 1.00, 1.00, 0.65, 0.92, 0.86);
const vec3 FACE_NORMAL[6] = vec3[](
    vec3(0.0, 0.0, 1.0),
    vec3(0.0, 0.0, -1.0),
    vec3(0.0, 1.0, 0.0),
    vec3(0.0, -1.0, 0.0),
    vec3(1.0, 0.0, 0.0),
    vec3(-1.0, 0.0, 0.0)
);
const float PIXELS_PER_BLOCK = 16.0;
const vec3 SKY_AMBIENT = vec3(0.48, 0.54, 0.66);
const vec3 SUN_COLOR = vec3(0.57, 0.48, 0.34);
const vec3 MIN_AMBIENT = vec3(0.025, 0.028, 0.040);
const vec3 SUN_DIR = normalize(vec3(0.45, 0.80, 0.38));

const int VOLUME_CHUNKS_XZ = 24;
const int VOLUME_CHUNKS_Y = 24;
const int VOLUME_CELLS = VOLUME_CHUNKS_XZ * VOLUME_CHUNKS_XZ * VOLUME_CHUNKS_Y;
const int WRAP_BIAS = VOLUME_CHUNKS_XZ * 65536;
const int TRACE_CHUNK_RADIUS = 11;
const int MAX_TRACE_STEPS = 64;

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

vec3 pixelCenter(uint face) {
    vec3 snapped = (floor(vWorldPos * PIXELS_PER_BLOCK) + 0.5) / PIXELS_PER_BLOCK;
    vec3 axis = abs(FACE_NORMAL[face]);
    return mix(snapped, vWorldPos, axis) + FACE_NORMAL[face] * 0.01;
}

float getShadowCreation(uint type) {
    if (type == 0u) return 0.0;
    if (type == 4u) return 0.0;
    if (type == 6u) return 0.0;
    return 1.0;
}

float sunVisibilityAlongRay(vec3 origin, vec3 dir) {
    ivec3 base = ivec3(floor(origin));
    vec3 start = origin - vec3(base);
    vec3 invDir = 1.0 / dir;
    ivec2 camChunk = ivec2(floor(pc.camPos.xz / 16.0));
    float t = 0.0;
    int cachedCell = -1;
    uint cachedHead = 0u;
    float visibility = 1.0;

    for (int i = 0; i < MAX_TRACE_STEPS; ++i) {
        ivec3 voxel = base + ivec3(floor(start + dir * t));
        if (voxel.y < 0 || voxel.y >= VOLUME_CHUNKS_Y * 16) return visibility;

        ivec3 chunk = voxel >> 4;
        if (any(greaterThan(abs(chunk.xz - camChunk), ivec2(TRACE_CHUNK_RADIUS)))) return visibility;

        int wrappedX = (chunk.x + WRAP_BIAS) % VOLUME_CHUNKS_XZ;
        int wrappedZ = (chunk.z + WRAP_BIAS) % VOLUME_CHUNKS_XZ;
        int cell = wrappedX + VOLUME_CHUNKS_XZ * (wrappedZ + VOLUME_CHUNKS_XZ * chunk.y);

        ivec3 boxMin = voxel;
        float boxSize = 1.0;
        uint head;
        if (cell == cachedCell) {
            head = cachedHead;
        } else {
            head = voxels.data[cell];
            cachedCell = cell;
            cachedHead = head;
        }

        if (head == 0u) {
            boxMin = chunk * 16;
            boxSize = 16.0;
        } else {
            ivec3 local = voxel & 15;
            int index = local.x + 16 * (local.z + 16 * local.y);
            uint word = voxels.data[VOLUME_CELLS + cell * 1024 + (index >> 2)];
            uint type = (word >> uint((index & 3) * 8)) & 0x3Fu;
            float creation = getShadowCreation(type);
            visibility *= (1.0 - creation);
            if (visibility < 0.01) return 0.0;
        }

        vec3 boundary = vec3(boxMin - base) + step(vec3(0.0), dir) * boxSize;
        vec3 tExit = (boundary - start) * invDir;
        t = max(t, min(tExit.x, min(tExit.y, tExit.z))) + 0.001;
    }

    return visibility;
}

float sunVisibility2Tap(vec3 origin, float softness) {
    vec3 up = abs(SUN_DIR.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 perp = normalize(cross(SUN_DIR, up));
    vec3 d1 = normalize(SUN_DIR + perp * softness);
    float v1 = sunVisibilityAlongRay(origin, d1);
    if (v1 < 0.01) return 0.0;
    vec3 d2 = normalize(SUN_DIR - perp * softness);
    float v2 = sunVisibilityAlongRay(origin, d2);
    return 0.5 * (v1 + v2);
}

void main() {
    uint face = vFaceIndex & 7u;
    uint blockId = vBlockId & 0x3Fu;
    bool emissive = (vFlags & 1u) != 0u || blockId == 4u;
    bool nearTerrain = (vFaceIndex & 8u) != 0u;

    vec4 light = vec4(0.0, 0.0, 0.0, 1.0);
    float ao = vAo;

    if (nearTerrain) {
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

    float blockLevel = max(light.r, max(light.g, light.b));
    vec3 blockLight = blockLevel > 0.0 ? light.rgb / blockLevel * lightCurve(blockLevel) * 1.25 : vec3(0.0);

    float facing = dot(FACE_NORMAL[face], SUN_DIR) > 0.0 ? 1.0 : 0.0;
    float sunVisibility = facing;
    if (nearTerrain && !emissive && facing > 0.0 && light.a > 0.0) {
        sunVisibility *= sunVisibility2Tap(pixelCenter(face), 0.006);
    }

    float shadowRemoval = clamp(blockLevel * 1.5, 0.0, 1.0) * facing;
    sunVisibility = max(sunVisibility, shadowRemoval * 0.95);

    vec3 skyLight = (SKY_AMBIENT + SUN_COLOR * sunVisibility) * lightCurve(light.a) * vSunShade;
    vec3 totalLight = MIN_AMBIENT + skyLight + blockLight * (1.0 - 0.45 * clamp(skyLight, 0.0, 1.0));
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
