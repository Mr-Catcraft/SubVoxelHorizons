#pragma once

#include "world/chunk.hpp"
#include "block/voxel_format.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

namespace world {
namespace detail {

struct CellFace {
    bool active = false;
    uint32_t blockId = 0;
    uint32_t flags2Bit = 0;
    std::array<uint8_t, 4> ao{3, 3, 3, 3};
    std::array<uint16_t, 4> light{};

    bool operator==(const CellFace& o) const {
        return active == o.active &&
               blockId == o.blockId &&
               flags2Bit == o.flags2Bit &&
               ao == o.ao &&
               light == o.light;
    }

    bool mergesAlongU() const {
        return ao[0] == ao[1] && ao[3] == ao[2] && light[0] == light[1] && light[3] == light[2];
    }

    bool mergesAlongV() const {
        return ao[0] == ao[3] && ao[1] == ao[2] && light[0] == light[3] && light[1] == light[2];
    }
};

struct QuadStream {
    std::vector<uint64_t> quads;
    std::vector<uint64_t> lights;
};

inline bool isSolid(uint8_t voxel) {
    const BlockType t = unpackBlockType(voxel);
    return t != BlockType::Air && t != BlockType::Water;
}

inline uint8_t cornerAo(bool s1, bool s2, bool cr) {
    if (s1 && s2) return 0u;
    const uint8_t occ = static_cast<uint8_t>(s1) + static_cast<uint8_t>(s2) + static_cast<uint8_t>(cr);
    return static_cast<uint8_t>(3u - std::min<uint8_t>(3u, occ));
}

inline uint16_t averageLight(const std::array<uint16_t, 4>& values, const std::array<bool, 4>& used) {
    uint32_t s0 = 0, s1 = 0, s2 = 0, s3 = 0;
    uint32_t count = 0;
    for (int i = 0; i < 4; ++i) {
        if (!used[i]) continue;
        const uint32_t v = values[i];
        s0 += v & 0x0Fu;
        s1 += (v >> 4) & 0x0Fu;
        s2 += (v >> 8) & 0x0Fu;
        s3 += (v >> 12) & 0x0Fu;
        ++count;
    }
    if (count == 0) return 0;
    if (count == 1) return packLight(s0, s1, s2, s3);
    if (count == 2) return packLight((s0 + 1) >> 1, (s1 + 1) >> 1, (s2 + 1) >> 1, (s3 + 1) >> 1);
    if (count == 4) return packLight((s0 + 2) >> 2, (s1 + 2) >> 2, (s2 + 2) >> 2, (s3 + 2) >> 2);

    return packLight((s0 + 1) / 3, (s1 + 1) / 3, (s2 + 1) / 3, (s3 + 1) / 3);
}

template<typename VoxelSampler, typename LightSampler>
void shadeFace(
    CellFace& face,
    const glm::ivec3& front,
    int uAxis,
    int vAxis,
    VoxelSampler&& sample,
    LightSampler&& lightSample)
{
    std::array<bool, 9> solid{};
    std::array<uint16_t, 9> light{};
    for (int dv = -1; dv <= 1; ++dv) {
        for (int du = -1; du <= 1; ++du) {
            glm::ivec3 p = front;
            p[uAxis] += du;
            p[vAxis] += dv;
            const int i = (du + 1) + 3 * (dv + 1);
            solid[i] = isSolid(sample(p.x, p.y, p.z));
            if (!solid[i]) {
                light[i] = lightSample(p.x, p.y, p.z);
            }
        }
    }
    const int cornerU[4] = {-1, +1, +1, -1};
    const int cornerV[4] = {-1, -1, +1, +1};
    for (int i = 0; i < 4; ++i) {
        const int side1 = 4 + cornerU[i];
        const int side2 = 4 + 3 * cornerV[i];
        const int corner = 4 + cornerU[i] + 3 * cornerV[i];
        face.ao[i] = cornerAo(solid[side1], solid[side2], solid[corner]);
        face.light[i] = averageLight(
            {light[4], light[side1], light[side2], light[corner]},
            {true, !solid[side1], !solid[side2], !solid[corner] && !(solid[side1] && solid[side2])});
    }
}

template<typename VoxelSampler, typename LightSampler>
void emitAxisGreedy(
    QuadStream& solidOut,
    QuadStream& waterOut,
    int baseX, int baseY, int baseZ,
    int axis, int dir, uint32_t faceIndex,
    VoxelSampler&& sample,
    LightSampler&& lightSample)
{
    const int uAxis = (axis + 1) % 3;
    const int vAxis = (axis + 2) % 3;
    const int dims[3] = {CHUNK_SIZE_X, CHUNK_SIZE_Y, CHUNK_SIZE_Z};
    const int sliceCount = dims[axis];
    const int uSize = dims[uAxis];
    const int vSize = dims[vAxis];

    constexpr size_t kMaskMax = std::max({
        static_cast<size_t>(CHUNK_SIZE_Y) * CHUNK_SIZE_Z,
        static_cast<size_t>(CHUNK_SIZE_X) * CHUNK_SIZE_Z,
        static_cast<size_t>(CHUNK_SIZE_X) * CHUNK_SIZE_Y
    });
    static_assert(kMaskMax <= 1024, "Mask too large for stack");

    std::array<CellFace, kMaskMax> mask{};
    std::array<uint8_t, kMaskMax> visited{};

    auto toWorld = [&](int a, int u, int v) -> glm::ivec3 {
        int c[3]{};
        c[axis] = a;
        c[uAxis] = u;
        c[vAxis] = v;
        return glm::ivec3(baseX + c[0], baseY + c[1], baseZ + c[2]);
    };

    const int maskCount = uSize * vSize;

    for (int s = 0; s < sliceCount; ++s) {
        std::memset(mask.data(), 0, static_cast<size_t>(maskCount) * sizeof(CellFace));
        std::memset(visited.data(), 0, static_cast<size_t>(maskCount));

        for (int v = 0; v < vSize; ++v) {
            for (int u = 0; u < uSize; ++u) {
                const glm::ivec3 wp = toWorld(s, u, v);
                const uint8_t vox = sample(wp.x, wp.y, wp.z);
                const BlockType selfType = unpackBlockType(vox);
                if (selfType == BlockType::Air) continue;

                glm::ivec3 front = wp;
                front[axis] += dir;
                const BlockType neighborType = unpackBlockType(sample(front.x, front.y, front.z));
                if (neighborType != BlockType::Air) {
                    if (neighborType != BlockType::Water) continue;
                    if (selfType == BlockType::Water) continue;
                }

                CellFace cf{};
                cf.active = true;
                cf.blockId = static_cast<uint32_t>(selfType);
                cf.flags2Bit = static_cast<uint32_t>(unpackVoxelFlags(vox));
                shadeFace(cf, front, uAxis, vAxis, sample, lightSample);
                mask[v * uSize + u] = cf;
            }
        }

        for (int v = 0; v < vSize; ++v) {
            for (int u = 0; u < uSize; ++u) {
                const size_t idx = static_cast<size_t>(v * uSize + u);
                if (visited[idx] || !mask[idx].active) continue;
                const CellFace target = mask[idx];

                int w = 1;
                while (target.mergesAlongU() && u + w < uSize) {
                    const size_t nIdx = static_cast<size_t>(v * uSize + (u + w));
                    if (visited[nIdx] || !(mask[nIdx] == target)) break;
                    ++w;
                }

                int h = 1;
                while (target.mergesAlongV() && v + h < vSize) {
                    bool rowOk = true;
                    for (int du = 0; du < w; ++du) {
                        const size_t nIdx = static_cast<size_t>((v + h) * uSize + (u + du));
                        if (visited[nIdx] || !(mask[nIdx] == target)) {
                            rowOk = false;
                            break;
                        }
                    }
                    if (!rowOk) break;
                    ++h;
                }

                for (int dv = 0; dv < h; ++dv) {
                    for (int du = 0; du < w; ++du) {
                        visited[static_cast<size_t>((v + dv) * uSize + (u + du))] = 1;
                    }
                }

                int originLocal[3]{};
                originLocal[axis] = (dir > 0) ? (s + 1) : s;
                originLocal[uAxis] = u;
                originLocal[vAxis] = v;

                const uint64_t quad = packQuad(
                    static_cast<uint64_t>(originLocal[0]),
                    static_cast<uint64_t>(originLocal[1]),
                    static_cast<uint64_t>(originLocal[2]),
                    static_cast<uint64_t>(w),
                    static_cast<uint64_t>(h),
                    static_cast<uint64_t>(faceIndex),
                    static_cast<uint64_t>(target.blockId),
                    static_cast<uint64_t>(target.flags2Bit),
                    static_cast<uint64_t>(target.ao[0]),
                    static_cast<uint64_t>(target.ao[1]),
                    static_cast<uint64_t>(target.ao[2]),
                    static_cast<uint64_t>(target.ao[3])
                );
                const uint64_t quadLight =
                    static_cast<uint64_t>(target.light[0]) |
                    (static_cast<uint64_t>(target.light[1]) << 16) |
                    (static_cast<uint64_t>(target.light[2]) << 32) |
                    (static_cast<uint64_t>(target.light[3]) << 48);

                QuadStream& out = target.blockId == static_cast<uint32_t>(BlockType::Water) ? waterOut : solidOut;
                out.quads.push_back(quad);
                out.lights.push_back(quadLight);
            }
        }
    }
}

}

template<typename VoxelSampler, typename LightSampler>
ChunkMeshData buildGreedyChunkMesh(
    int chunkX, int chunkY, int chunkZ,
    VoxelSampler&& sampler,
    LightSampler&& lightSampler)
{
    detail::QuadStream solid;
    detail::QuadStream water;
    solid.quads.reserve(2048);
    solid.lights.reserve(2048);
    water.quads.reserve(512);
    water.lights.reserve(512);

    const int bx = chunkX * CHUNK_SIZE_X;
    const int by = chunkY * CHUNK_SIZE_Y;
    const int bz = chunkZ * CHUNK_SIZE_Z;

    detail::emitAxisGreedy(solid, water, bx, by, bz, 2,  1, 0, sampler, lightSampler);
    detail::emitAxisGreedy(solid, water, bx, by, bz, 2, -1, 1, sampler, lightSampler);
    detail::emitAxisGreedy(solid, water, bx, by, bz, 1,  1, 2, sampler, lightSampler);
    detail::emitAxisGreedy(solid, water, bx, by, bz, 1, -1, 3, sampler, lightSampler);
    detail::emitAxisGreedy(solid, water, bx, by, bz, 0,  1, 4, sampler, lightSampler);
    detail::emitAxisGreedy(solid, water, bx, by, bz, 0, -1, 5, sampler, lightSampler);

    ChunkMeshData mesh;
    mesh.waterOffset = static_cast<uint32_t>(solid.quads.size());
    mesh.waterCount = static_cast<uint32_t>(water.quads.size());
    mesh.quads = std::move(solid.quads);
    mesh.quads.insert(mesh.quads.end(), water.quads.begin(), water.quads.end());
    mesh.quads.insert(mesh.quads.end(), solid.lights.begin(), solid.lights.end());
    mesh.quads.insert(mesh.quads.end(), water.lights.begin(), water.lights.end());
    return mesh;
}

template<typename VoxelSampler, typename LightSampler>
ChunkMeshData buildGreedyChunkMesh(
    const Chunk& chunk,
    VoxelSampler&& sampler,
    LightSampler&& lightSampler)
{
    return buildGreedyChunkMesh(
        chunk.chunkX(), chunk.chunkY(), chunk.chunkZ(),
        std::forward<VoxelSampler>(sampler),
        std::forward<LightSampler>(lightSampler));
}

}
