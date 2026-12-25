#include "world/mesher.hpp"
#include <algorithm>
#include <array>
#include <vector>

namespace world {
namespace {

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

bool isSolid(uint8_t voxel) {
    const BlockType t = unpackBlockType(voxel);
    return t != BlockType::Air && t != BlockType::Water;
}

uint8_t cornerAo(bool s1, bool s2, bool cr) {
    if (s1 && s2) return 0u;
    const uint8_t occ = static_cast<uint8_t>(s1) + static_cast<uint8_t>(s2) + static_cast<uint8_t>(cr);
    return static_cast<uint8_t>(3u - std::min<uint8_t>(3u, occ));
}

uint16_t averageLight(const std::array<uint16_t, 4>& values, const std::array<bool, 4>& used) {
    std::array<uint32_t, 4> sum{};
    uint32_t count = 0;
    for (int i = 0; i < 4; ++i) {
        if (!used[i]) continue;
        for (int c = 0; c < 4; ++c) {
            sum[c] += (values[i] >> (c * 4)) & 0x0Fu;
        }
        ++count;
    }
    if (count == 0) return 0;
    for (auto& s : sum) s = (s + count / 2) / count;
    return packLight(sum[0], sum[1], sum[2], sum[3]);
}

void shadeFace(
    CellFace& face,
    const glm::ivec3& front,
    int uAxis,
    int vAxis,
    const WorldVoxelSampler& sample,
    const WorldLightSampler& lightSample)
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
                light[i] = lightSample ? lightSample(p.x, p.y, p.z) : LIGHT_FULL_SKY;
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

void emitAxisGreedy(
    QuadStream& solidOut,
    QuadStream& waterOut,
    int baseX, int baseY, int baseZ,
    int axis, int dir, uint32_t faceIndex,
    const WorldVoxelSampler& sample,
    const WorldLightSampler& lightSample)
{
    const int uAxis = (axis + 1) % 3;
    const int vAxis = (axis + 2) % 3;
    const int dims[3] = {CHUNK_SIZE_X, CHUNK_SIZE_Y, CHUNK_SIZE_Z};
    const int sliceCount = dims[axis];
    const int uSize = dims[uAxis];
    const int vSize = dims[vAxis];
    std::array<CellFace, CHUNK_SIZE_X * CHUNK_SIZE_Z> mask{};
    std::array<uint8_t, CHUNK_SIZE_X * CHUNK_SIZE_Z> visited{};

    auto toWorld = [&](int a, int u, int v) -> glm::ivec3 {
        int c[3]{};
        c[axis] = a;
        c[uAxis] = u;
        c[vAxis] = v;
        return glm::ivec3(baseX + c[0], baseY + c[1], baseZ + c[2]);
    };

    for (int s = 0; s < sliceCount; ++s) {
        std::fill(mask.begin(), mask.end(), CellFace{});
        std::fill(visited.begin(), visited.end(), uint8_t{0});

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
                mask[static_cast<size_t>(v * uSize + u)] = cf;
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

ChunkMeshData buildGreedyChunkMesh(const Chunk& chunk, const WorldVoxelSampler& sampler, const WorldLightSampler& lightSampler) {
    QuadStream solid;
    QuadStream water;
    solid.quads.reserve(2048);
    solid.lights.reserve(2048);
    water.quads.reserve(512);
    water.lights.reserve(512);

    const int bx = chunk.chunkX() * CHUNK_SIZE_X;
    const int by = chunk.chunkY() * CHUNK_SIZE_Y;
    const int bz = chunk.chunkZ() * CHUNK_SIZE_Z;

    emitAxisGreedy(solid, water, bx, by, bz, 2,  1, 0, sampler, lightSampler);
    emitAxisGreedy(solid, water, bx, by, bz, 2, -1, 1, sampler, lightSampler);
    emitAxisGreedy(solid, water, bx, by, bz, 1,  1, 2, sampler, lightSampler);
    emitAxisGreedy(solid, water, bx, by, bz, 1, -1, 3, sampler, lightSampler);
    emitAxisGreedy(solid, water, bx, by, bz, 0,  1, 4, sampler, lightSampler);
    emitAxisGreedy(solid, water, bx, by, bz, 0, -1, 5, sampler, lightSampler);

    ChunkMeshData mesh;
    mesh.waterOffset = static_cast<uint32_t>(solid.quads.size());
    mesh.waterCount = static_cast<uint32_t>(water.quads.size());
    mesh.quads = std::move(solid.quads);
    mesh.quads.insert(mesh.quads.end(), water.quads.begin(), water.quads.end());
    mesh.quads.insert(mesh.quads.end(), solid.lights.begin(), solid.lights.end());
    mesh.quads.insert(mesh.quads.end(), water.lights.begin(), water.lights.end());
    return mesh;
}

}
