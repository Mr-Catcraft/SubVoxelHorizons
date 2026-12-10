#version 450

layout(push_constant) uniform PushConstants {
    mat4 viewProj;
    vec4 chunkOriginAndSun;
    vec4 camPos;
    float time;
} pc;

layout(std430, set = 0, binding = 0) readonly buffer QuadBuffer {
    uvec2 quads[];
} ssbo;

struct ChunkInfo {
    vec4 aabbMin;
    vec4 aabbMax;
    uvec4 offsetCount;
};

layout(std430, set = 0, binding = 2) readonly buffer ChunkBuffer {
    ChunkInfo chunks[];
} chunkSSBO;

layout(location = 0) flat out uint vFaceIndex;
layout(location = 1) flat out uint vBlockId;
layout(location = 2) flat out uint vFlags;
layout(location = 3) out float vAo;
layout(location = 4) flat out float vSunShade;
layout(location = 5) flat out float vTime;
layout(location = 6) out vec3 vWorldPos;

vec2 cornerUV(uint cornerId, float w, float h) {
    if (cornerId == 0u) return vec2(0.0, 0.0);
    if (cornerId == 1u) return vec2(w,   0.0);
    if (cornerId == 2u) return vec2(w,   h);
    return vec2(0.0, h);
}

vec3 quadCornerPos(uint faceIndex, vec3 origin, vec2 uv) {
    if (faceIndex == 0u) return origin + vec3(uv.x, uv.y, 0.0);
    if (faceIndex == 1u) return origin + vec3(uv.x, uv.y, 0.0);
    if (faceIndex == 2u) return origin + vec3(uv.y, 0.0, uv.x);
    if (faceIndex == 3u) return origin + vec3(uv.y, 0.0, uv.x);
    if (faceIndex == 4u) return origin + vec3(0.0, uv.x, uv.y);
    return origin + vec3(0.0, uv.x, uv.y);
}

void main() {
    uint chunkIdx = gl_InstanceIndex;
    ChunkInfo chunk = chunkSSBO.chunks[chunkIdx];

    uint quadIdx = chunk.offsetCount.x + (uint(gl_VertexIndex) / 6u);
    uint triVert = uint(gl_VertexIndex) % 6u;

    uvec2 q = ssbo.quads[quadIdx];
    uint lo = q.x;
    uint hi = q.y;

    float lx = float(lo & 0x1Fu);
    float ly = float((lo >> 5u) & 0x1Fu);
    float lz = float((lo >> 10u) & 0x1Fu);
    float w  = float(((lo >> 15u) & 0x1Fu) + 1u);
    float h  = float(((lo >> 20u) & 0x1Fu) + 1u);
    uint faceIndex = (lo >> 25u) & 0x07u;

    uint blockId = hi & 0x3Fu;
    uint flags   = (hi >> 6u) & 0x03u;
    uint ao0     = (hi >> 8u) & 0x03u;
    uint ao1     = (hi >> 10u) & 0x03u;
    uint ao2     = (hi >> 12u) & 0x03u;
    uint ao3     = (hi >> 14u) & 0x03u;

    uint cornerOrderPos[6] = uint[](0u, 1u, 2u, 0u, 2u, 3u);
    uint cornerOrderNeg[6] = uint[](0u, 2u, 1u, 0u, 3u, 2u);

    bool isNeg = (faceIndex == 1u || faceIndex == 3u || faceIndex == 5u);
    uint cId = isNeg ? cornerOrderNeg[triVert] : cornerOrderPos[triVert];

    uint aoArr[4] = uint[](ao0, ao1, ao2, ao3);

    vec2 uv = cornerUV(cId, w, h);
    vec3 localPos = quadCornerPos(faceIndex, vec3(lx, ly, lz), uv);
    vec3 worldPos = chunk.aabbMin.xyz + localPos;

    vFaceIndex = faceIndex;
    vBlockId = blockId;
    vFlags = flags;
    vAo = mix(0.65, 1.0, float(aoArr[cId]) / 3.0);
    vSunShade = pc.chunkOriginAndSun.w;
    vTime = pc.time;
    vWorldPos = worldPos;

    gl_Position = pc.viewProj * vec4(worldPos, 1.0);
}
