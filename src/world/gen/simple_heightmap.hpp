#pragma once

#include "world/gen/noise.hpp"

namespace world::gen {

class SimpleHeightmap {
public:
    explicit SimpleHeightmap(uint64_t seed);

    int heightAt(int wx, int wz) const;

    static int surfaceBlockY(int height) { return height; }

private:
    NoiseLayer continental_;
    NoiseLayer erosion_;
    NoiseLayer detail_;
    NoiseLayer ridge_;
    DomainWarp warp_;
};

}
