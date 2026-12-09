#include "world/gen/simple_heightmap.hpp"
#include "world/voxel_format.hpp"

#include <algorithm>
#include <cmath>

namespace world::gen {

namespace {

constexpr int kSeaLevel = WORLD_SEA_LEVEL;

float smoothstep(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float baseHeightFromContinental(float cont) {
    if (cont < 0.0f) {
        return cont * 40.0f;
    }
    return cont * 50.0f + cont * cont * 60.0f;
}

}

SimpleHeightmap::SimpleHeightmap(uint64_t seed) {
    continental_.configure(seed ^ 0xC0FFEE01ULL, 0.006f, 4, 2.0f, 0.5f);
    erosion_.configure(seed ^ 0xC0FFEE02ULL, 0.015f, 3, 2.0f, 0.5f);
    detail_.configure(seed ^ 0xC0FFEE03ULL, 0.08f, 3, 2.0f, 0.5f);
    ridge_.configureRidged(seed ^ 0xC0FFEE04ULL, 0.01f, 3, 2.0f, 0.5f);
    warp_.configure(seed ^ 0xC0FFEE05ULL, 0.005f, 40.0f);
}

int SimpleHeightmap::heightAt(int wx, int wz) const {
    const float fx = static_cast<float>(wx);
    const float fz = static_cast<float>(wz);

    float wxp, wzp;
    warp_.apply(fx, fz, wxp, wzp);

    const float cont = continental_.sample(wxp, wzp);
    const float ero  = erosion_.sample(wxp, wzp);
    const float det  = detail_.sample(fx, fz);

    float h = static_cast<float>(kSeaLevel) + baseHeightFromContinental(cont);

    const float erosionFactor = 1.0f - 0.5f * smoothstep(-1.0f, 1.0f, ero);
    const float variation = h - static_cast<float>(kSeaLevel);
    h = static_cast<float>(kSeaLevel) + variation * erosionFactor;

    h += det * 3.0f;

    if (cont > 0.3f) {
        const float ridge = ridge_.sample(fx, fz);
        const float ridgeBoost = smoothstep(0.6f, 0.9f, ridge);
        const float inlandFactor = smoothstep(0.3f, 0.7f, cont);
        h += ridgeBoost * inlandFactor * 100.0f;
    }

    const int yi = static_cast<int>(std::floor(h));
    return std::clamp(yi, 1, WORLD_MAX_Y - 4);
}

}
