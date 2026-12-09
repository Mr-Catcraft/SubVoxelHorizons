#pragma once

#include "world/world.hpp"

#include <string>

namespace world::gen {

void dumpBiomeMapPPM(const World& world, int x0, int z0, int width, int height,const std::string& path);

}
