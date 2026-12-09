#include "world/mesher.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace world {

namespace {

struct CellFace {
    bool active = false;
    uint32_t blockId = 0;
    uint32_t flags2Bit = 0;
    uint8_t ao = 3;

    bool operator==(const CellFace& o) const {
        return active == o.active &&
               blockId == o.blockId &&
               flags2Bit == o.flags2Bit &&
               ao == o.ao;
    }
};

bool isSolid(uint8_t voxel) {
    return unpackBlockType(voxel) != BlockType::Air;
}

uint8_t cornerAo(bool s1, bool s2, bool cr) {
    if (s1 && s2) {
        return 0u;
    }
    const uint8_t occ = static_cast<uint8_t>(s1) + static_cast<uint8_t>(s2) + static_cast<uint8_t>(cr);
    return static_cast<uint8_t>(3u - std::min<uint8_t>(3u, occ));
}

void emitAxisGreedy(ChunkMeshData& out, int baseX, int baseY, int baseZ, int axis, int dir, uint32_t faceIndex, const WorldVoxelSampler& sample) {
    const int uAxis = (axis + 1) % 3;
    const int vAxis = (axis + 2) % 3;

    const int dims[3] = {CHUNK_SIZE_X, CHUNK_SIZE_Y, CHUNK_SIZE_Z};
    const int sliceCount = dims[axis];
    const int uSize = dims[uAxis];
    const int vSize = dims[vAxis];

    std::vector<CellFace> mask(static_cast<size_t>(uSize * vSize));
    std::vector<bool> visited(static_cast<size_t>(uSize * vSize));

    auto toWorld = [&](int a, int u, int v) -> glm::ivec3 {
        int c[3]{};
        c[axis] = a;
        c[uAxis] = u;
        c[vAxis] = v;
        return glm::ivec3(baseX + c[0], baseY + c[1], baseZ + c[2]);
    };

    auto sampleAt = [&](int a, int u, int v, int da, int du, int dv) -> bool {
        const glm::ivec3 p = toWorld(a, u, v);
        int d[3]{};
        d[axis] = da;
        d[uAxis] = du;
        d[vAxis] = dv;
        return isSolid(sample(p.x + d[0], p.y + d[1], p.z + d[2]));
    };

    for (int s = 0; s < sliceCount; ++s) {
        std::fill(mask.begin(), mask.end(), CellFace{});
        std::fill(visited.begin(), visited.end(), false);

        for (int v = 0; v < vSize; ++v) {
            for (int u = 0; u < uSize; ++u) {
                const glm::ivec3 wp = toWorld(s, u, v);
                const uint8_t vox = sample(wp.x, wp.y, wp.z);
                if (!isSolid(vox)) {
                    continue;
                }

                int nd[3]{};
                nd[axis] = dir;
                const uint8_t neighbor = sample(wp.x + nd[0], wp.y + nd[1], wp.z + nd[2]);
                if (isSolid(neighbor)) {
                    continue;
                }

                uint8_t aoSum = 0;
                for (int cv : {-1, 1}) {
                    for (int cu : {-1, 1}) {
                        int du1[3]{}, du2[3]{}, dcr[3]{};
                        du1[uAxis] = cu;
                        du1[axis] = dir;

                        du2[vAxis] = cv;
                        du2[axis] = dir;

                        dcr[uAxis] = cu;
                        dcr[vAxis] = cv;
                        dcr[axis] = dir;

                        const bool s1 = sampleAt(s, u, v, du1[axis], du1[uAxis], du1[vAxis]);
                        const bool s2 = sampleAt(s, u, v, du2[axis], du2[uAxis], du2[vAxis]);
                        const bool cr = sampleAt(s, u, v, dcr[axis], dcr[uAxis], dcr[vAxis]);
                        aoSum += cornerAo(s1, s2, cr);
                    }
                }

                CellFace cf{};
                cf.active = true;
                cf.blockId = static_cast<uint32_t>(unpackBlockType(vox));
                cf.flags2Bit = static_cast<uint32_t>(unpackVoxelFlags(vox));
                cf.ao = static_cast<uint8_t>(std::min<uint32_t>(3u, (aoSum + 2u) / 4u));
                mask[static_cast<size_t>(v * uSize + u)] = cf;
            }
        }

        for (int v = 0; v < vSize; ++v) {
            for (int u = 0; u < uSize; ++u) {
                const size_t idx = static_cast<size_t>(v * uSize + u);
                if (visited[idx] || !mask[idx].active) {
                    continue;
                }

                const CellFace target = mask[idx];

                int w = 1;
                while (u + w < uSize) {
                    const size_t nIdx = static_cast<size_t>(v * uSize + (u + w));
                    if (visited[nIdx] || !(mask[nIdx] == target)) {
                        break;
                    }
                    ++w;
                }

                int h = 1;
                while (v + h < vSize) {
                    bool rowOk = true;
                    for (int du = 0; du < w; ++du) {
                        const size_t nIdx = static_cast<size_t>((v + h) * uSize + (u + du));
                        if (visited[nIdx] || !(mask[nIdx] == target)) {
                            rowOk = false;
                            break;
                        }
                    }
                    if (!rowOk) {
                        break;
                    }
                    ++h;
                }

                for (int dv = 0; dv < h; ++dv) {
                    for (int du = 0; du < w; ++du) {
                        visited[static_cast<size_t>((v + dv) * uSize + (u + du))] = true;
                    }
                }

                const int planeCoord = (dir > 0) ? (s + 1) : s;
                int originLocal[3]{};
                originLocal[axis] = planeCoord;
                originLocal[uAxis] = u;
                originLocal[vAxis] = v;

                const uint64_t q = packQuad(
                    static_cast<uint64_t>(originLocal[0]),
                    static_cast<uint64_t>(originLocal[1]),
                    static_cast<uint64_t>(originLocal[2]),
                    static_cast<uint64_t>(w),
                    static_cast<uint64_t>(h),
                    static_cast<uint64_t>(faceIndex),
                    static_cast<uint64_t>(target.blockId),
                    static_cast<uint64_t>(target.flags2Bit),
                    static_cast<uint64_t>(target.ao),
                    static_cast<uint64_t>(target.ao),
                    static_cast<uint64_t>(target.ao),
                    static_cast<uint64_t>(target.ao)
                );
                out.quads.push_back(q);
            }
        }
    }
}

}

ChunkMeshData buildGreedyChunkMesh(const Chunk& chunk, const WorldVoxelSampler& sampler) {
    ChunkMeshData mesh;
    mesh.quads.reserve(2048);

    const int bx = chunk.chunkX() * CHUNK_SIZE_X;
    const int by = chunk.chunkY() * CHUNK_SIZE_Y;
    const int bz = chunk.chunkZ() * CHUNK_SIZE_Z;

    emitAxisGreedy(mesh, bx, by, bz, 2,  1, 0, sampler);
    emitAxisGreedy(mesh, bx, by, bz, 2, -1, 1, sampler);
    emitAxisGreedy(mesh, bx, by, bz, 1,  1, 2, sampler);
    emitAxisGreedy(mesh, bx, by, bz, 1, -1, 3, sampler);
    emitAxisGreedy(mesh, bx, by, bz, 0,  1, 4, sampler);
    emitAxisGreedy(mesh, bx, by, bz, 0, -1, 5, sampler);

    if (mesh.quads.size() > 3000) {
        std::fprintf(stderr,
            "[WARN] Chunk (%d,%d,%d) quads=%zu (near slot capacity 4096)\n",
            chunk.chunkX(), chunk.chunkY(), chunk.chunkZ(), mesh.quads.size());
    }

    return mesh;
}

}
