#include "world/gen/climate.hpp"

namespace world::gen {

ClimateSampler::ClimateSampler(uint64_t seed) {
    continental_  .configure(seed ^ 0xA1ULL, 0.0025f, 4, 2.0f, 0.5f);
    erosion_      .configure(seed ^ 0xA2ULL, 0.0080f, 3, 2.0f, 0.5f);
    peaksValleys_ .configure(seed ^ 0xA3ULL, 0.0200f, 4, 2.0f, 0.5f);
    weirdness_    .configure(seed ^ 0xA4ULL, 0.0400f, 2, 2.0f, 0.5f);
    temperature_  .configure(seed ^ 0xA5ULL, 0.00085f, 2, 2.0f, 0.5f);
    humidity_     .configure(seed ^ 0xA6ULL, 0.00070f, 2, 2.0f, 0.5f);
    river_        .configure(seed ^ 0xA7ULL, 0.0120f, 3, 2.0f, 0.5f);

    contWarp_.configure(seed ^ 0xA8ULL, 0.004f, 50.0f);
}

Climate ClimateSampler::sample(float x, float z) const {
    float wx, wz;
    contWarp_.apply(x, z, wx, wz);

    Climate c;
    c.continentalness = continental_.sample(wx, wz);
    c.erosion         = erosion_.sample(wx, wz);
    c.peaksAndValleys = peaksValleys_.sample(x, z);
    c.weirdness       = weirdness_.sample(x, z);
    c.temperature     = temperature_.sample(x, z);
    c.humidity        = humidity_.sample(x, z);
    c.riverNoise      = river_.sample(x, z);
    return c;
}

}
