#pragma once

#include <cstdint>

namespace world::gen {

inline uint64_t splitmix64(uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

inline uint64_t hashCoord(int64_t x, int64_t z, uint64_t salt) {
    uint64_t h = salt;
    h ^= static_cast<uint64_t>(x) * 0x9E3779B97F4A7C15ULL;
    h ^= static_cast<uint64_t>(z) * 0xBF58476D1CE4E5B9ULL;
    h ^= (h >> 30);
    h *= 0xBF58476D1CE4E5B9ULL;
    h ^= (h >> 27);
    h *= 0x94D049BB133111EBULL;
    return h ^ (h >> 31);
}

inline float hashToFloat(uint64_t h) {
    return static_cast<float>(h >> 11) * (2.0f / 9007199254740992.0f) - 1.0f;
}

}
