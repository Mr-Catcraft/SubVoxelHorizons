#pragma once

#include <cstdint>

class FastNoiseLite;

namespace world::gen {

class NoiseLayer {
public:
    NoiseLayer() = default;
    ~NoiseLayer();

    NoiseLayer(const NoiseLayer&) = delete;
    NoiseLayer& operator=(const NoiseLayer&) = delete;
    NoiseLayer(NoiseLayer&& other) noexcept;
    NoiseLayer& operator=(NoiseLayer&& other) noexcept;

    void configure(uint64_t seed, float frequency, int octaves = 4, float lacunarity = 2.0f, float gain = 0.5f);

    void configureRidged(uint64_t seed, float frequency, int octaves = 4, float lacunarity = 2.0f, float gain = 0.5f);

    float sample(float x, float z) const;
    float sample3D(float x, float y, float z) const;

private:
    FastNoiseLite* noise_ = nullptr;
};

struct DomainWarp {
    NoiseLayer warpX;
    NoiseLayer warpZ;
    float strength = 30.0f;

    void configure(uint64_t seed, float frequency, float warpStrength);
    void apply(float x, float z, float& outX, float& outZ) const;
};

}
