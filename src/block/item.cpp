#include "block/item.hpp"

#include <cassert>

namespace world {

namespace {

constexpr ItemDef kItems[] = {
    { ItemId::None,      "NONE",        ItemRarity::Common,   BlockType::Air,       0,   0,   0   },
    { ItemId::Grass,     "ТРАВА",       ItemRarity::Common,   BlockType::Grass,     82,  158, 61  },
    { ItemId::Dirt,      "ЗЕМЛЯ",       ItemRarity::Common,   BlockType::Dirt,      140, 102, 61  },
    { ItemId::Stone,     "КАМЕНЬ",      ItemRarity::Common,   BlockType::Stone,     140, 140, 148 },
    { ItemId::Glowstone, "СВЕТОКАМЕНЬ", ItemRarity::Uncommon, BlockType::Glowstone, 242, 217, 89  },
    { ItemId::Sand,      "ПЕСОК",       ItemRarity::Common,   BlockType::Sand,      217, 199, 140 },
    { ItemId::Snow,      "СНЕГ",        ItemRarity::Common,   BlockType::Snow,      235, 240, 247 },
};

constexpr size_t kItemCount = sizeof(kItems) / sizeof(kItems[0]);

}

uint8_t ItemStack::maxStack() const noexcept {
    if (id == ItemId::None) return 0;
    return stackLimit(itemDef(id).rarity);
}

bool itemExists(ItemId id) noexcept {
    return static_cast<size_t>(id) < kItemCount;
}

const ItemDef& itemDef(ItemId id) noexcept {
    const size_t idx = static_cast<size_t>(id);
    assert(idx < kItemCount && "invalid ItemId");
    return kItems[idx];
}

ItemId itemIdFromBlockType(BlockType bt) noexcept {
    switch (bt) {
        case BlockType::Grass:     return ItemId::Grass;
        case BlockType::Dirt:      return ItemId::Dirt;
        case BlockType::Stone:     return ItemId::Stone;
        case BlockType::Glowstone: return ItemId::Glowstone;
        case BlockType::Sand:      return ItemId::Sand;
        case BlockType::Snow:      return ItemId::Snow;
        default:                   return ItemId::None;
    }
}

}
