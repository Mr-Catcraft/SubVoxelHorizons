#pragma once

#include "block/voxel_format.hpp"

#include <cstdint>

namespace world {

enum class ItemRarity : uint8_t {
    Common   = 0,
    Uncommon = 1,
    Tool     = 2,
};

inline constexpr uint8_t stackLimit(ItemRarity r) noexcept {
    switch (r) {
        case ItemRarity::Common:   return 240;
        case ItemRarity::Uncommon: return 120;
        case ItemRarity::Tool:     return 1;
    }
    return 1;
}

enum class ItemId : uint16_t {
    None = 0,
    Grass,
    Dirt,
    Stone,
    Glowstone,
    Sand,
    Snow,
    Count
};

struct ItemStack {
    ItemId   id    = ItemId::None;
    uint8_t  count = 0;

    bool empty() const noexcept { return id == ItemId::None || count == 0; }
    uint8_t maxStack() const noexcept;
};

struct ItemDef {
    ItemId      id;
    const char* name;
    ItemRarity  rarity;
    BlockType   placeable;
    uint8_t     r, g, b;
};

bool           itemExists(ItemId id) noexcept;
const ItemDef& itemDef(ItemId id) noexcept;
ItemId         itemIdFromBlockType(BlockType bt) noexcept;

}
