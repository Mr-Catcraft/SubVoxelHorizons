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

    if (chunk.offsetCount.z == 0u || chunk.offsetCount.w != 0u) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        vFaceIndex = 0u; vBlockId = 0u; vFlags = 0u;
        vAo = 1.0; vSunShade = 1.0; vTime = 0.0;
        vWorldPos = vec3(0.0);
        return;
    }

    uint quadIdx = chunk.offsetCount.x + (uint(gl_VertexIndex) / 6u);
    uint triVert = uint(gl_VertexIndex) % 6u;

    uvec2 q = ssbo.quads[quadIdx];
    uint lo = q.x;
    uint hi = q.y;

    float lx = float(lo & 0xFu);
    float ly = float((lo >> 4u) & 0x1FFu);
    float lz = float((lo >> 13u) & 0xFu);
    float w  = float(((lo >> 17u) & 0x1FFu) + 1u);
    uint faceIndex = (lo >> 26u) & 0x7u;

    float h = float((hi & 0x1FFu) + 1u);
    uint blockId = (hi >> 9u) & 0x3Fu;
    uint flags   = (hi >> 15u) & 0x3u;

    uint cornerOrderPos[6] = uint[](0u, 1u, 2u, 0u, 2u, 3u);
    uint cornerOrderNeg[6] = uint[](0u, 2u, 1u, 0u, 3u, 2u);

    bool isNeg = (faceIndex == 1u || faceIndex == 3u || faceIndex == 5u);
    uint cId = isNeg ? cornerOrderNeg[triVert] : cornerOrderPos[triVert];

    vec2 uv = cornerUV(cId, w, h);
    vec3 localPos = quadCornerPos(faceIndex, vec3(lx, ly, lz), uv);
    vec3 worldPos = chunk.aabbMin.xyz + localPos;


    vFaceIndex = faceIndex;
    vBlockId = blockId;
    vFlags = flags;
    vAo = 1.0;
    vSunShade = pc.chunkOriginAndSun.w;
    vTime = pc.time;
    vWorldPos = worldPos;

    gl_Position = pc.viewProj * vec4(worldPos, 1.0);
}
