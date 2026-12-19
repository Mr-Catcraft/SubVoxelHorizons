#include "world/far_mesh.hpp"

#include <algorithm>
#include <vector>

namespace world {

uint64_t packFarQuad(
    uint32_t x, uint32_t y, uint32_t z,
    uint32_t width, uint32_t height,
    uint32_t faceIndex, uint32_t blockId, uint32_t flags)
{
    const uint32_t lo = (x & 0xFu) | ((y & 0x1FFu) << 4) | ((z & 0xFu) << 13) | (((width - 1u) & 0x1FFu) << 17) | ((faceIndex & 0x7u) << 26);
    const uint32_t hi = ((height - 1u) & 0x1FFu) | ((blockId & 0x3Fu) << 9) | ((flags & 0x3u) << 15);
    return static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32);
}

FarMeshData buildFarColumnMesh(
    const uint16_t* gridHeights,
    const BlockType* gridTopBlocks,
    const BlockType* gridFillBlocks,
    int res,
    int step)
{
    const int gridRes = res + 2;

    auto gh = [&](int gx, int gz) -> uint32_t {
        return static_cast<uint32_t>(gridHeights[gz * gridRes + gx]);
    };
    auto gt = [&](int gx, int gz) -> uint32_t {
        return static_cast<uint32_t>(gridTopBlocks[gz * gridRes + gx]);
    };
    auto gf = [&](int gx, int gz) -> uint32_t {
        return static_cast<uint32_t>(gridFillBlocks[gz * gridRes + gx]);
    };

    FarMeshData mesh;
    mesh.quads.reserve(static_cast<size_t>(res) * res * 4);

    auto emitSolid = [&](uint32_t x, uint32_t y, uint32_t z, uint32_t width, uint32_t height, uint32_t face, uint32_t bId) {
        mesh.quads.push_back(packFarQuad(x, y, z, width, height, face, bId, 0u));
    };

    std::vector<uint8_t> visited(static_cast<size_t>(res) * res, 0);

    for (int gz = 1; gz <= res; ++gz) {
        for (int gx = 1; gx <= res; ++gx) {
            const int cellIdx = (gz - 1) * res + (gx - 1);
            if (visited[cellIdx]) continue;

            const uint32_t tId = gt(gx, gz);
            if (tId == 0u) { visited[cellIdx] = 1; continue; }
            const uint32_t hh = gh(gx, gz);

            int w = 1;
            while (gx + w <= res) {
                const int nIdx = (gz - 1) * res + (gx + w - 1);
                if (visited[nIdx]) break;
                if (gh(gx + w, gz) != hh) break;
                if (gt(gx + w, gz) != tId) break;
                ++w;
            }

            int h = 1;
            while (gz + h <= res) {
                bool rowOk = true;
                for (int dx = 0; dx < w; ++dx) {
                    const int nIdx = (gz + h - 1) * res + (gx + dx - 1);
                    if (visited[nIdx]) { rowOk = false; break; }
                    if (gh(gx + dx, gz + h) != hh) { rowOk = false; break; }
                    if (gt(gx + dx, gz + h) != tId) { rowOk = false; break; }
                }
                if (!rowOk) break;
                ++h;
            }

            for (int dz = 0; dz < h; ++dz) {
                for (int dx = 0; dx < w; ++dx) {
                    visited[(gz - 1 + dz) * res + (gx - 1 + dx)] = 1;
                }
            }

            emitSolid(static_cast<uint32_t>((gx - 1) * step),
                      hh + 1u,
                      static_cast<uint32_t>((gz - 1) * step),
                      static_cast<uint32_t>(h * step),
                      static_cast<uint32_t>(w * step),
                      2u, tId);
        }
    }

    for (int gz = 1; gz <= res; ++gz) {
        for (int gx = 1; gx <= res; ++gx) {
            const uint32_t hh  = gh(gx, gz);
            const uint32_t fId = gf(gx, gz);

            {
                const uint32_t hL = gh(gx - 1, gz);
                if (hh > hL) {
                    emitSolid(static_cast<uint32_t>((gx - 1) * step), hL + 1u,
                              static_cast<uint32_t>((gz - 1) * step),
                              hh - hL, static_cast<uint32_t>(step), 5u, fId);
                } else if (hL > hh) {
                    emitSolid(static_cast<uint32_t>((gx - 1) * step), hh + 1u,
                              static_cast<uint32_t>((gz - 1) * step),
                              hL - hh, static_cast<uint32_t>(step), 4u, gf(gx - 1, gz));
                }
            }
            {
                const uint32_t hR = gh(gx + 1, gz);
                if (hh > hR) {
                    emitSolid(static_cast<uint32_t>(gx * step), hR + 1u,
                              static_cast<uint32_t>((gz - 1) * step),
                              hh - hR, static_cast<uint32_t>(step), 4u, fId);
                } else if (hR > hh) {
                    emitSolid(static_cast<uint32_t>(gx * step), hh + 1u,
                              static_cast<uint32_t>((gz - 1) * step),
                              hR - hh, static_cast<uint32_t>(step), 5u, gf(gx + 1, gz));
                }
            }
            {
                const uint32_t hB = gh(gx, gz - 1);
                if (hh > hB) {
                    emitSolid(static_cast<uint32_t>((gx - 1) * step), hB + 1u,
                              static_cast<uint32_t>((gz - 1) * step),
                              static_cast<uint32_t>(step), hh - hB, 1u, fId);
                } else if (hB > hh) {
                    emitSolid(static_cast<uint32_t>((gx - 1) * step), hh + 1u,
                              static_cast<uint32_t>((gz - 1) * step),
                              static_cast<uint32_t>(step), hB - hh, 0u, gf(gx, gz - 1));
                }
            }
            {
                const uint32_t hF = gh(gx, gz + 1);
                if (hh > hF) {
                    emitSolid(static_cast<uint32_t>((gx - 1) * step), hF + 1u,
                              static_cast<uint32_t>(gz * step),
                              static_cast<uint32_t>(step), hh - hF, 0u, fId);
                } else if (hF > hh) {
                    emitSolid(static_cast<uint32_t>((gx - 1) * step), hh + 1u,
                              static_cast<uint32_t>(gz * step),
                              static_cast<uint32_t>(step), hF - hh, 1u, gf(gx, gz + 1));
                }
            }
        }
    }

    mesh.solidCount = static_cast<uint32_t>(mesh.quads.size());

    mesh.waterOffset = mesh.solidCount;

    const int seaY = WORLD_SEA_LEVEL;
    std::vector<uint8_t> wVisited(static_cast<size_t>(res) * res, 0);

    for (int gz = 1; gz <= res; ++gz) {
        for (int gx = 1; gx <= res; ++gx) {
            const int cellIdx = (gz - 1) * res + (gx - 1);
            if (wVisited[cellIdx]) continue;
            if (gh(gx, gz) >= static_cast<uint32_t>(seaY)) { wVisited[cellIdx] = 1; continue; }

            int w = 1;
            while (gx + w <= res) {
                const int nIdx = (gz - 1) * res + (gx + w - 1);
                if (wVisited[nIdx]) break;
                if (gh(gx + w, gz) >= static_cast<uint32_t>(seaY)) break;
                ++w;
            }
            int h = 1;
            while (gz + h <= res) {
                bool rowOk = true;
                for (int dx = 0; dx < w; ++dx) {
                    const int nIdx = (gz + h - 1) * res + (gx + dx - 1);
                    if (wVisited[nIdx]) { rowOk = false; break; }
                    if (gh(gx + dx, gz + h) >= static_cast<uint32_t>(seaY)) { rowOk = false; break; }
                }
                if (!rowOk) break;
                ++h;
            }
            for (int dz = 0; dz < h; ++dz) {
                for (int dx = 0; dx < w; ++dx) {
                    wVisited[(gz - 1 + dz) * res + (gx - 1 + dx)] = 1;
                }
            }

            mesh.quads.push_back(packFarQuad(
                static_cast<uint32_t>((gx - 1) * step),
                static_cast<uint32_t>(seaY) + 1u,
                static_cast<uint32_t>((gz - 1) * step),
                static_cast<uint32_t>(h * step),
                static_cast<uint32_t>(w * step),
                2u, static_cast<uint32_t>(BlockType::Water), 0u));
        }
    }

    mesh.waterCount = static_cast<uint32_t>(mesh.quads.size()) - mesh.waterOffset;
    return mesh;
}

}
