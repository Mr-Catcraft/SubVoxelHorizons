#include "world/gen/noise.hpp"

#include "FastNoiseLite.h"

#include <utility>

namespace world::gen {

NoiseLayer::~NoiseLayer() { delete noise_; }

NoiseLayer::NoiseLayer(NoiseLayer&& other) noexcept : noise_(other.noise_) {
    other.noise_ = nullptr;
}

NoiseLayer& NoiseLayer::operator=(NoiseLayer&& other) noexcept {
    if (this != &other) {
        delete noise_;
        noise_ = other.noise_;
        other.noise_ = nullptr;
    }
    return *this;
}

void NoiseLayer::configure(uint64_t seed, float frequency,
                           int octaves, float lacunarity, float gain) {
    delete noise_;
    noise_ = new FastNoiseLite(static_cast<int>(seed));
    noise_->SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2S);
    noise_->SetFrequency(frequency);
    noise_->SetFractalType(FastNoiseLite::FractalType_FBm);
    noise_->SetFractalOctaves(octaves);
    noise_->SetFractalLacunarity(lacunarity);
    noise_->SetFractalGain(gain);
}

void NoiseLayer::configureRidged(uint64_t seed, float frequency,
                                 int octaves, float lacunarity, float gain) {
    delete noise_;
    noise_ = new FastNoiseLite(static_cast<int>(seed));
    noise_->SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2S);
    noise_->SetFrequency(frequency);
    noise_->SetFractalType(FastNoiseLite::FractalType_Ridged);
    noise_->SetFractalOctaves(octaves);
    noise_->SetFractalLacunarity(lacunarity);
    noise_->SetFractalGain(gain);
}

float NoiseLayer::sample(float x, float z) const {
    if (!noise_) return 0.0f;
    return noise_->GetNoise(x, z);
}

float NoiseLayer::sample3D(float x, float y, float z) const {
    if (!noise_) return 0.0f;
    return noise_->GetNoise(x, y, z);
}

void DomainWarp::configure(uint64_t seed, float frequency, float warpStrength) {
    warpX.configure(seed ^ 0xA1B2C3D4E5F60718ULL, frequency);
    warpZ.configure(seed ^ 0x18273645F6E7D8C9ULL, frequency);
    strength = warpStrength;
}

void DomainWarp::apply(float x, float z, float& outX, float& outZ) const {
    const float dx = warpX.sample(x, z) * strength;
    const float dz = warpZ.sample(x, z) * strength;
    outX = x + dx;
    outZ = z + dz;
}

}
