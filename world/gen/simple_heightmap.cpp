#include "world/gen/simple_heightmap.hpp"

#include <algorithm>
#include <cmath>

namespace world::gen {

namespace {
constexpr int kSeaLevel = 6;
constexpr float kContinentalAmp = 4.5f;
constexpr float kDetailAmp = 1.8f;
constexpr float kPeakAmp = 3.0f;
}

SimpleHeightmap::SimpleHeightmap(uint64_t seed) {
    continental_.configure(seed ^ 0xC0FFEE01ULL, 0.012f, 4, 2.0f, 0.5f);
    erosion_.configure(seed ^ 0xC0FFEE02ULL, 0.025f, 3, 2.0f, 0.5f);
    detail_.configure(seed ^ 0xC0FFEE03ULL, 0.09f, 3, 2.0f, 0.5f);
    ridge_.configureRidged(seed ^ 0xC0FFEE04ULL, 0.02f, 3, 2.0f, 0.5f);
    warp_.configure(seed ^ 0xC0FFEE05ULL, 0.008f, 20.0f);
}

int SimpleHeightmap::heightAt(int wx, int wz) const {
    float fx = static_cast<float>(wx);
    float fz = static_cast<float>(wz);

    float wxp, wzp;
    warp_.apply(fx, fz, wxp, wzp);

    const float cont = continental_.sample(wxp, wzp);       // [-1, 1]
    const float ero  = erosion_.sample(wxp, wzp);           // [-1, 1]
    const float det  = detail_.sample(fx, fz);              // [-1, 1]
    const float r    = ridge_.sample(fx, fz);               // [-1, 1]

    float h = static_cast<float>(kSeaLevel) + cont * kContinentalAmp;
    h += det * kDetailAmp;

    const float erosionFactor = std::clamp(0.5f + 0.5f * (1.0f - ero) * 0.5f, 0.0f, 1.0f);
    const float peakBoost = std::max(0.0f, r) * kPeakAmp * (1.0f - ero * 0.5f - 0.5f);
    h += peakBoost * erosionFactor;

    int yi = static_cast<int>(std::floor(h));
    return std::clamp(yi, 1, 14);
}

}
